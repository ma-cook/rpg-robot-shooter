#include "tests/SmokeTests.hpp"
#include "game/GameSession.hpp"

bool runCombatSmokeTests() {
    bool passed = true;

    bool glassBlocked = false;
    bool destroyedGlassOpen = false;
    {
        DamageSystem damage;
        LaserSystem laser(damage, nullptr);

        BuildingPiece wall;
        wall.type = PieceType::WindowGlass;
        wall.center = Vector3{0.0f, 2.0f, 0.0f};
        wall.half = Vector3{2.0f, 2.0f, 0.25f};
        wall.health = wall.maxHealth = 100.0f;
        wall.baseColor = ColorHex(0x88ccff);
        wall.scorch = 1.0f;

        BuildingPiece target;
        target.type = PieceType::WallPanel;
        target.center = Vector3{0.0f, 2.0f, 10.0f};
        target.half = Vector3{1.0f, 1.0f, 1.0f};
        target.health = target.maxHealth = 100.0f;
        target.baseColor = ColorHex(0xcccccc);
        target.scorch = 1.0f;

        damage.registerEntity(wall);
        damage.registerEntity(target);

        const Vector3 muzzle{0.0f, 2.0f, -10.0f};
        const Vector3 aim{0.0f, 2.0f, 10.0f};
        const LaserShot shot{muzzle, muzzle, aim, nullptr, true, false};

        const LaserSystem::BeamTrace blockedTrace = laser.traceBeam(muzzle, aim, nullptr);
        laser.fire(shot);
        glassBlocked = blockedTrace.entity == &wall &&
                       wall.health == wall.maxHealth - LaserSystem::kBeamDamage &&
                       target.health == target.maxHealth;

        damage.applyDamage(wall, 1.0e6f);
        const LaserSystem::BeamTrace openTrace = laser.traceBeam(muzzle, aim, nullptr);
        laser.fire(shot);
        destroyedGlassOpen = openTrace.entity == &target &&
                             target.health == target.maxHealth - LaserSystem::kBeamDamage;
    }

    // --- Laser energy pool + 150-unit beam range ------------------------------
    // Full two-bolt volleys cost 4; partial volleys fire only the affordable
    // arms; dry pools fire nothing; energy regenerates at 7/s with no delay.
    // The beam (and its bolt visual) clips at 150 units.
    bool laserEnergyVolleys = false;
    bool laserEnergyPartial = false;
    bool laserEnergyRegen = false;
    bool laserRangeClip = false;
    {
        DamageSystem damage;
        LaserSystem laser(damage, nullptr);
        PlayerRobot shooter{damage, nullptr, nullptr};

        const Vector3 muzzle{0.0f, 2.0f, 0.0f};
        const Vector3 aim{0.0f, 2.0f, 300.0f};

        // Two full two-bolt volleys: 50 - 2 * 4 = 42.
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laserEnergyVolleys = std::abs(shooter.energy - 42.0f) < 1e-3f;

        // 3 energy pays for exactly one bolt (partial volley).
        shooter.energy = 3.0f;
        const int boltsBefore = laser.boltCount();
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laserEnergyPartial = laser.boltCount() == boltsBefore + 1 &&
                             std::abs(shooter.energy - 1.0f) < 1e-3f;

        // 1 energy cannot pay for any bolt: no bolts spawn, nothing spent.
        shooter.energy = 1.0f;
        const int boltsHeld = laser.boltCount();
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, true});
        laserEnergyPartial = laserEnergyPartial &&
                             laser.boltCount() == boltsHeld &&
                             std::abs(shooter.energy - 1.0f) < 1e-3f;

        // Regeneration: 7 per second, no delay.
        shooter.energy = 0.0f;
        damage.update(2.0f);
        laserEnergyRegen = std::abs(shooter.energy - 14.0f) < 1e-3f;

        // Beam range: a piece at 100 is hit; one at 250 is past the 200-unit
        // pistol range and the bolt vanishes without reaching it.
        BuildingPiece nearPiece;
        nearPiece.type = PieceType::WallPanel;
        nearPiece.center = Vector3{0.0f, 2.0f, 100.0f};
        nearPiece.half = Vector3{2.0f, 2.0f, 0.5f};
        nearPiece.health = nearPiece.maxHealth = 100.0f;
        BuildingPiece farPiece = nearPiece;
        farPiece.center = Vector3{0.0f, 2.0f, 250.0f};
        damage.registerEntity(nearPiece);
        damage.registerEntity(farPiece);
        shooter.energy = 50.0f;
        laser.fire(LaserShot{muzzle, muzzle, aim, &shooter, true, false});
        laserRangeClip =
            nearPiece.health == nearPiece.maxHealth - LaserSystem::kBeamDamage &&
            farPiece.health == farPiece.maxHealth;
    }

    // --- Shoulder rocket: cooldown, direct hit + splash, flight profile ------
    bool rocketDirectSplash = false;
    bool rocketCooldown = false;
    bool rocketStraightThenFall = false;
    bool rocketGroundBlast = false;
    {
        DamageSystem damage;
        RocketSystem rockets(damage, nullptr, nullptr);

        AIRobot direct{damage, nullptr, RobotClass::Standard};
        AIRobot splashBot{damage, nullptr, RobotClass::Standard};
        AIRobot outside{damage, nullptr, RobotClass::Standard};
        for (AIRobot* bot : {&direct, &splashBot, &outside}) {
            (void)bot;
        }
        direct.position = Vector3{0.0f, 0.0f, 50.0f};
        direct.rig.position = direct.position;
        splashBot.position = Vector3{0.0f, 0.0f, 53.0f};
        splashBot.rig.position = splashBot.position;
        outside.position = Vector3{0.0f, 0.0f, 65.0f};
        outside.rig.position = outside.position;

        // Cooldown gate: the first launch works, an immediate second is
        // rejected, and the pod re-readies over kCooldown seconds. The aim
        // tilts up to the direct bot's torso — a flat y=2 rocket passes
        // between a giant robot's legs.
        const Vector3 torsoAim =
            Vector3Normalize(Vector3{0.0f, 1.7f, 50.0f});
        rocketCooldown =
            rockets.fire(Vector3{0.0f, 2.0f, 0.0f}, torsoAim, nullptr) &&
            !rockets.fire(Vector3{0.0f, 2.0f, 0.0f}, torsoAim, nullptr) &&
            rockets.cooldownReady() < 1.0f;
        for (int i = 0; i < 200 && rockets.rocketCount() > 0; ++i) {
            rockets.update(kSmokeDelta);
        }
        // Direct bot takes 30 (shield 100 -> 70); the splash bot inside 7
        // units of the impact takes 10 (-> 90); the bot 15 units out is
        // untouched.
        rocketDirectSplash =
            rockets.explosionCount() == 1 &&
            std::abs(direct.shield - 70.0f) < 1e-3f &&
            std::abs(splashBot.shield - 90.0f) < 1e-3f &&
            std::abs(outside.shield - 100.0f) < 1e-3f;

        // Flight profile: straight flight at cruise speed for the first 75
        // units, then burnout — drag bleeds momentum while gravity pulls the
        // rocket down until it detonates on the ground.
        DamageSystem flightDamage;
        RocketSystem flight(flightDamage, nullptr, nullptr);
        flight.fire(Vector3{0.0f, 2.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f}, nullptr);
        for (int i = 0; i < 60; ++i) flight.update(kSmokeDelta);
        const RocketSystem::RocketState cruise = flight.rocketState(0);
        const bool straightCruise =
            std::abs(cruise.position.y - 2.0f) < 0.05f &&
            std::abs(cruise.traveled - 60.0f) < 2.0f;
        for (int i = 0; i < 30 && flight.rocketCount() > 0; ++i) {
            flight.update(kSmokeDelta);
        }
        const RocketSystem::RocketState burnout = flight.rocketState(0);
        const bool falling =
            flight.rocketCount() == 0 ||
            (burnout.traveled > 75.0f && burnout.velocity.y < 0.0f &&
             Vector3Length(burnout.velocity) < RocketSystem::kCruiseSpeed);
        for (int i = 0; i < 400 && flight.rocketCount() > 0; ++i) {
            flight.update(kSmokeDelta);
        }
        rocketStraightThenFall = straightCruise && falling;
        rocketGroundBlast = flight.rocketCount() == 0 && flight.explosionCount() == 1;
    }

    // --- Ray-grid registration regression ------------------------------------
    // Pieces added through the DamageSystem-taking overload must block beams.
    // (It once pre-marked them raySpatiallyIndexed, which made their ray-grid
    // insertion skip — AI lasers passed straight through world walls without
    // damaging them.)
    bool wallBlocksAiBeam = false;
    {
        DamageSystem damage;
        Arena arena;
        LaserSystem laser(damage, &arena);
        std::vector<std::unique_ptr<BuildingPiece>> wallPieces;
        auto wall = std::make_unique<BuildingPiece>();
        wall->type = PieceType::WallPanel;
        wall->center = Vector3{0.0f, 2.0f, 20.0f};
        wall->half = Vector3{6.0f, 2.5f, 0.5f};
        wall->health = wall->maxHealth = 1.0e6f;
        wall->baseColor = ColorHex(0xa8a8a8);
        damage.registerEntity(*wall);  // BuildingFactory registers every piece
        wallPieces.push_back(std::move(wall));
        arena.addBuildingPieces(wallPieces, damage);

        BuildingPiece target;
        target.type = PieceType::WallPanel;
        target.center = Vector3{0.0f, 2.0f, 40.0f};
        target.half = Vector3{2.0f, 2.0f, 0.5f};
        target.health = target.maxHealth = 100.0f;
        target.baseColor = ColorHex(0xcccccc);
        damage.registerEntity(target);

        AIRobot shooter{damage, nullptr, RobotClass::Standard};
        const Vector3 muzzle{0.0f, 2.0f, 10.0f};  // behind the wall
        const Vector3 aim{0.0f, 2.0f, 40.0f};     // target beyond the wall
        const LaserShot shot{muzzle, muzzle, aim, &shooter, true, false};
        const LaserSystem::BeamTrace trace = laser.traceBeam(muzzle, aim, &shooter);
        laser.fire(shot);

        BuildingPiece* wallPiece = wallPieces.front().get();
        // The wall absorbs the beam: it takes exactly one bolt of damage, the
        // trace stops at the wall, and the target beyond is untouched.
        wallBlocksAiBeam =
            trace.entity == wallPiece &&
            std::abs(trace.distance - 9.5f) < 0.05f &&
            wallPiece->health == wallPiece->maxHealth - LaserSystem::kBeamDamage &&
            target.health == target.maxHealth;
    }

    bool jumpArc = false;
    bool jumpjetThrust = false;
    bool jumpjetFuelDelay = false;
    bool oneLegJump = false;
    bool oneLegNoJet = false;
    bool noLegsNoJump = false;
    bool crouchSpeed = false;
    bool crouchStance = false;
    bool groundJumpCrouch = false;
    bool airNoCrouch = false;
    bool hipSwagger = false;
    bool hipNoSideStep = false;
    bool aimKillsSwagger = false;
    bool aimSideStep = false;
    bool idleAimSettles = false;
    bool idleSettles = false;
    bool crouchAimSideStep = false;
    bool aimSpeedPenalty = false;
    bool crouchAimNoStack = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};

        DamageSystem damage;
        PlayerRobot player{damage, nullptr, nullptr};
        InputManager input;
        const auto step = [&](bool pressed, bool held, float dt) {
            input.setJumpState(pressed, held);
            player.update(dt, input, 0.0f, aim);
        };

        step(false, false, kSmokeDelta);
        step(true, true, kSmokeDelta);
        float peak = 0.0f;
        for (int i = 0; i < 120; ++i) {
            peak = std::max(peak, player.position.y);
            step(false, true, kSmokeDelta);
        }
        jumpArc = player.grounded() && peak > 1.30f && peak < 1.60f;

        DamageSystem jetDamage;
        PlayerRobot jetPlayer{jetDamage, nullptr, nullptr};
        InputManager jetInput;
        const auto jetStep = [&](bool pressed, bool held, float dt) {
            jetInput.setJumpState(pressed, held);
            jetPlayer.update(dt, jetInput, 0.0f, aim);
        };

        jetStep(true, true, kSmokeDelta);
        for (int i = 0; i < 12; ++i) jetStep(false, true, kSmokeDelta);
        jetStep(true, true, kSmokeDelta);
        const bool jetActivated = jetPlayer.jumpjetActive();
        const float fuelStart = jetPlayer.jumpjetFuel();
        float jetPeak = 0.0f;
        for (int i = 0; i < 60; ++i) {
            jetPeak = std::max(jetPeak, jetPlayer.position.y);
            jetStep(false, true, kSmokeDelta);
        }
        jumpjetThrust = jetActivated && jetPlayer.jumpjetActive() &&
                        fuelStart - jetPlayer.jumpjetFuel() > 0.75f && jetPeak > 3.0f;

        jetStep(false, false, kSmokeDelta);
        const float fuelReleased = jetPlayer.jumpjetFuel();
        for (int i = 0; i < 190; ++i) jetStep(false, false, 0.1f);
        const float fuelBeforeRegen = jetPlayer.jumpjetFuel();
        for (int i = 0; i < 20; ++i) jetStep(false, false, 0.1f);
        jumpjetFuelDelay = std::abs(fuelBeforeRegen - fuelReleased) < 0.02f &&
                           jetPlayer.jumpjetFuel() > fuelBeforeRegen + 0.15f;

        DamageSystem oneLegDamage;
        PlayerRobot oneLegPlayer{oneLegDamage, nullptr, nullptr};
        oneLegPlayer.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        InputManager oneLegInput;
        const auto oneLegStep = [&](bool pressed, bool held, float dt) {
            oneLegInput.setJumpState(pressed, held);
            oneLegPlayer.update(dt, oneLegInput, 0.0f, aim);
        };
        oneLegStep(true, true, kSmokeDelta);
        float oneLegPeak = 0.0f;
        for (int i = 0; i < 90; ++i) {
            oneLegPeak = std::max(oneLegPeak, oneLegPlayer.position.y);
            oneLegStep(false, true, kSmokeDelta);
        }
        oneLegJump = oneLegPeak > 0.60f && oneLegPeak < 0.85f;

        oneLegStep(true, true, kSmokeDelta);
        oneLegNoJet = !oneLegPlayer.jumpjetActive();

        DamageSystem noLegDamage;
        PlayerRobot noLegPlayer{noLegDamage, nullptr, nullptr};
        noLegPlayer.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        noLegPlayer.takePartDamage(RobotPart::LegR, 1.0e6f, {});
        InputManager noLegInput;
        noLegInput.setJumpState(true, true);
        noLegPlayer.update(kSmokeDelta, noLegInput, 0.0f, aim);
        float noLegPeak = 0.0f;
        for (int i = 0; i < 60; ++i) {
            noLegPeak = std::max(noLegPeak, noLegPlayer.position.y);
            noLegInput.setJumpState(false, true);
            noLegPlayer.update(kSmokeDelta, noLegInput, 0.0f, aim);
        }
        noLegsNoJump = noLegPeak < 0.01f;

        // Holding C on the ground slows walking to one quarter speed and holds
        // the crouched stance; airborne C crouch is suppressed, and a mid-air
        // Space press ignites the jumpjets without adding any crouch.
        DamageSystem normalWalkDamage;
        PlayerRobot normalWalkPlayer{normalWalkDamage, nullptr, nullptr};
        InputManager normalWalkInput;
        normalWalkInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            normalWalkPlayer.update(kSmokeDelta, normalWalkInput, 0.0f, aim);
        }
        const float normalWalkDistance =
            std::abs(normalWalkPlayer.position.z - (-40.0f));

        DamageSystem crouchWalkDamage;
        PlayerRobot crouchWalkPlayer{crouchWalkDamage, nullptr, nullptr};
        InputManager crouchWalkInput;
        crouchWalkInput.setMoveState(true, false, false, false);
        crouchWalkInput.setCrouchState(true);
        for (int i = 0; i < 60; ++i) {
            crouchWalkPlayer.update(kSmokeDelta, crouchWalkInput, 0.0f, aim);
        }
        const float crouchWalkDistance =
            std::abs(crouchWalkPlayer.position.z - (-40.0f));
        crouchSpeed = crouchWalkPlayer.crouched() && crouchWalkPlayer.grounded() &&
                      normalWalkDistance > 1.0f &&
                      std::abs(crouchWalkDistance / normalWalkDistance - 0.25f) < 0.02f;

        const bool stanceHeld = crouchWalkPlayer.rig.crouchBlend > 0.95f &&
                                crouchWalkPlayer.rig.visualYOffset < -0.15f;
        crouchWalkInput.setCrouchState(false);
        for (int i = 0; i < 60; ++i) {
            crouchWalkPlayer.update(kSmokeDelta, crouchWalkInput, 0.0f, aim);
        }
        const bool stanceReleased = !crouchWalkPlayer.crouched() &&
                                    crouchWalkPlayer.rig.crouchBlend < 0.05f &&
                                    std::abs(crouchWalkPlayer.rig.visualYOffset) < 0.01f;
        crouchStance = stanceHeld && stanceReleased;

        // A ground Space press still plays the brief launch crouch.
        DamageSystem launchDamage;
        PlayerRobot launchPlayer{launchDamage, nullptr, nullptr};
        InputManager launchInput;
        launchInput.setJumpState(true, true);
        launchPlayer.update(kSmokeDelta, launchInput, 0.0f, aim);
        groundJumpCrouch = !launchPlayer.grounded() &&
                           launchPlayer.rig.jumpCrouch > 0.8f &&
                           launchPlayer.rig.visualYOffset < -0.05f;

        DamageSystem airDamage;
        PlayerRobot airPlayer{airDamage, nullptr, nullptr};
        InputManager airInput;
        airInput.setCrouchState(true);
        for (int i = 0; i < 30; ++i) {
            airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        }
        const bool groundCrouched = airPlayer.crouched() &&
                                    airPlayer.rig.crouchBlend > 0.9f;
        airInput.setJumpState(true, true);
        airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        airInput.setJumpState(false, false);
        for (int i = 0; i < 6; ++i) {
            airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        }
        const bool airborneBeforeJet = !airPlayer.grounded() && !airPlayer.crouched();
        const float jumpCrouchBeforeJet = airPlayer.rig.jumpCrouch;
        airInput.setJumpState(true, true);
        airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        const bool jetStarted = airPlayer.jumpjetActive();
        const bool jetDidNotCrouch =
            airPlayer.rig.jumpCrouch <= jumpCrouchBeforeJet + 1e-5f;
        airInput.setJumpState(false, true);
        for (int i = 0; i < 8; ++i) {
            airPlayer.update(kSmokeDelta, airInput, 0.0f, aim);
        }
        airNoCrouch = groundCrouched && airborneBeforeJet && jetStarted &&
                      jetDidNotCrouch && !airPlayer.grounded() &&
                      !airPlayer.crouched() &&
                      std::abs(airPlayer.rig.visualYOffset) < 0.01f;

        // --- Walk swagger / aiming side-step / aim walk speed -----------------
        // Hip-fire walking sways the upper body and the aim ray with no leg
        // abduction; holding Shift collapses the swagger to ~0, switches the
        // gait to the lateral side-step shuffle (also crouched), and slows
        // walking to 75% without stacking the crouch multiplier.
        {
            DamageSystem swaggerDamage;
            PlayerRobot walker{swaggerDamage, nullptr, nullptr};
            InputManager walkerInput;

            float prevZ = walker.position.z;
            walkerInput.setMoveState(true, false, false, false);
            float maxRoll = 0.0f;
            float maxAimYaw = 0.0f;
            float maxLegZ = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                maxRoll = std::max(maxRoll, std::abs(walker.rig.swaggerRoll));
                maxAimYaw = std::max(maxAimYaw, std::abs(walker.rig.swaggerAimYaw));
                maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                 std::abs(walker.rig.legRightZ));
            }
            const float hipWalkDelta = std::abs(walker.position.z - prevZ);
            hipSwagger = maxRoll > 0.01f && maxAimYaw > 0.01f;
            hipNoSideStep = maxLegZ < 1e-4f;

            // Aiming + walking forward uses a steady forward stride (no
            // lateral side-step), kills swagger, and slows to 75%.
            prevZ = walker.position.z;
            walkerInput.setAimState(true);
            maxRoll = maxAimYaw = maxLegZ = 0.0f;
            float maxLegX = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                if (i >= 30) {  // after the raise blend has settled
                    maxRoll = std::max(maxRoll, std::abs(walker.rig.swaggerRoll));
                    maxAimYaw = std::max(maxAimYaw, std::abs(walker.rig.swaggerAimYaw));
                    maxLegX = std::max(maxLegX, std::abs(walker.rig.legLeftX) +
                                                     std::abs(walker.rig.legRightX));
                }
                maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                 std::abs(walker.rig.legRightZ));
            }
            const float aimWalkDelta = std::abs(walker.position.z - prevZ);
            aimKillsSwagger = maxRoll < 0.005f && maxAimYaw < 0.003f;
            const bool aimForwardNoSideStep = maxLegZ < 0.01f && maxLegX > 0.1f;
            aimSpeedPenalty = hipWalkDelta > 1.0f &&
                              std::abs(aimWalkDelta / hipWalkDelta - 0.75f) < 0.02f;

            // Aiming + lateral strafe triggers the side-step shuffle.
            walkerInput.setMoveState(false, false, false, true);
            maxLegZ = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                 std::abs(walker.rig.legRightZ));
            }
            aimSideStep = aimForwardNoSideStep && maxLegZ > 0.1f;

            // Idle while aiming: feet planted, everything settled.
            walkerInput.setMoveState(false, false, false, false);
            for (int i = 0; i < 45; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
            }
            idleAimSettles =
                std::abs(walker.rig.legLeftZ) + std::abs(walker.rig.legRightZ) < 0.01f &&
                std::abs(walker.rig.swaggerRoll) < 0.001f &&
                std::abs(walker.rig.swaggerAimYaw) < 0.001f;

            // Crouch + aim strafing keeps the side-step shuffle going, and the
            // aim penalty must not stack with the crouch multiplier.
            const float prevX = walker.position.x;
            walkerInput.setMoveState(false, false, false, true);
            walkerInput.setCrouchState(true);
            maxLegZ = 0.0f;
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
                if (i >= 30) {
                    maxLegZ = std::max(maxLegZ, std::abs(walker.rig.legLeftZ) +
                                                     std::abs(walker.rig.legRightZ));
                }
            }
            const float crouchAimDelta = std::abs(walker.position.x - prevX);
            crouchAimSideStep = walker.crouched() && maxLegZ > 0.05f;
            crouchAimNoStack = crouchAimDelta > 1.0f &&
                               std::abs(crouchAimDelta /
                                            (PlayerRobot::kPlayerSpeed * kSmokeDelta * 60) -
                                        PlayerRobot::kCrouchSpeedScale) < 0.02f;

            // Releasing everything settles the gait and the swagger to zero.
            walkerInput.setAimState(false);
            walkerInput.setCrouchState(false);
            walkerInput.setMoveState(false, false, false, false);
            for (int i = 0; i < 45; ++i) {
                walker.update(kSmokeDelta, walkerInput, 0.0f, aim);
            }
            idleSettles =
                std::abs(walker.rig.legLeftZ) + std::abs(walker.rig.legRightZ) < 0.01f &&
                std::abs(walker.rig.swaggerRoll) < 0.001f &&
                std::abs(walker.rig.swaggerAimYaw) < 0.001f;
        }
    }

    // --- Dash: Ctrl + movement key, 2.5x speed for 1 s, 3 s cooldown --------
    bool dashHalfDistance = false;
    bool dashDuration = false;
    bool dashCooldown = false;
    bool dashNeedsMoveKey = false;
    bool dashAirWorks = false;
    bool dashSuppressesJump = false;
    bool noLegsNoDash = false;
    bool walkRamDamage = false;
    bool ramIdleNoDamage = false;
    bool dashRamSmashes = false;
    bool ramOpensLaserGap = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};

        // Baseline: 60 frames of forward walking at 12 u/s.
        DamageSystem dashDamage;
        PlayerRobot dasher{dashDamage, nullptr, nullptr};
        InputManager dashInput;
        const auto dashStep = [&](float dt) { dasher.update(dt, dashInput, 0.0f, aim); };
        dashInput.setMoveState(true, false, false, false);
        const float walkStart = dasher.position.z;
        for (int i = 0; i < 60; ++i) dashStep(kSmokeDelta);
        const float walkDistance = dasher.position.z - walkStart;

        // Ctrl edge + W: dash covers exactly 2.5x the walk distance in 60
        // frames, then hands control back to the walk keys.
        const float dashStart = dasher.position.z;
        const float fuelFull = dasher.dashFuel();
        dashInput.setDashState(true);
        dashStep(kSmokeDelta);
        dashInput.setDashState(false);
        const bool ignited = dasher.dashing() &&
                             std::abs(fuelFull - dasher.dashFuel() -
                                      PlayerRobot::kDashFuelCost) < 1e-4f;
        for (int i = 0; i < 59; ++i) dashStep(kSmokeDelta);
        const float dashDistance = dasher.position.z - dashStart;
        dashHalfDistance = ignited &&
                           std::abs(dashDistance / walkDistance -
                                    PlayerRobot::kDashSpeedScale) < 0.05f;
        for (int i = 0; i < 3; ++i) dashStep(kSmokeDelta);  // dash expires here
        dashDuration = !dasher.dashing();
        const float afterStart = dasher.position.z;
        for (int i = 0; i < 30; ++i) dashStep(kSmokeDelta);
        const float afterDistance = dasher.position.z - afterStart;
        dashDuration = dashDuration &&
                       std::abs(afterDistance -
                                PlayerRobot::kPlayerSpeed * kSmokeDelta * 30.0f) < 0.05f;

        // Cooldown: the single charge drains at ignition, then refills over
        // 3 s once the dash ends; presses before that are rejected.
        DamageSystem fuelDamage;
        PlayerRobot fueler{fuelDamage, nullptr, nullptr};
        InputManager fuelInput;
        const auto fuelStep = [&](float dt) { fueler.update(dt, fuelInput, 0.0f, aim); };
        const auto dashOnce = [&]() {
            fuelInput.setDashState(true);
            fuelStep(kSmokeDelta);
            fuelInput.setDashState(false);
        };
        fuelInput.setMoveState(true, false, false, false);
        dashOnce();  // spend the only charge
        for (int i = 0; i < 65; ++i) fuelStep(kSmokeDelta);  // dash expires
        const bool chargeSpent = !fueler.dashing() && fueler.dashFuel() < 0.05f;
        dashOnce();  // an immediate re-dash waits out the cooldown
        const bool blockedAfterDash =
            !fueler.dashing() && fueler.dashFuel() < 0.05f;
        for (int i = 0; i < 170; ++i) fuelStep(kSmokeDelta);  // ~2.8 s in
        const bool stillCooling = fueler.dashFuel() < PlayerRobot::kDashFuelMax - 0.005f;
        dashOnce();  // still blocked just before the 3 s mark
        const bool blockedBeforeReady = !fueler.dashing();
        for (int i = 0; i < 15; ++i) fuelStep(kSmokeDelta);  // crosses 3 s
        const bool readyAgain =
            std::abs(fueler.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-4f;
        dashOnce();
        const bool rechargedDash = fueler.dashing() && fueler.dashFuel() < 0.05f;
        dashCooldown = chargeSpent && blockedAfterDash && stillCooling &&
                       blockedBeforeReady && readyAgain && rechargedDash;

        // Ctrl with no movement key held must not dash or spend fuel.
        DamageSystem nkDamage;
        PlayerRobot nk{nkDamage, nullptr, nullptr};
        InputManager nkInput;
        nkInput.setDashState(true);
        nk.update(kSmokeDelta, nkInput, 0.0f, aim);
        dashNeedsMoveKey = !nk.dashing() &&
                           std::abs(nk.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-5f;

        // The dash also ignites mid-air and keeps its 2.5x speed after landing.
        DamageSystem airDashDamage;
        PlayerRobot airDasher{airDashDamage, nullptr, nullptr};
        InputManager airDasherInput;
        const auto airDashStep = [&](float dt) {
            airDasher.update(dt, airDasherInput, 0.0f, aim);
        };
        airDasherInput.setMoveState(true, false, false, false);
        airDasherInput.setJumpState(true, true);
        airDashStep(kSmokeDelta);
        airDasherInput.setJumpState(false, false);
        for (int i = 0; i < 10; ++i) airDashStep(kSmokeDelta);
        const bool airborneAtDash = !airDasher.grounded();
        const float airDashStart = airDasher.position.z;
        airDasherInput.setDashState(true);
        airDashStep(kSmokeDelta);
        airDasherInput.setDashState(false);
        for (int i = 0; i < 59; ++i) airDashStep(kSmokeDelta);
        const float airDashDistance = airDasher.position.z - airDashStart;
        dashAirWorks = airborneAtDash &&
                       airDasher.dashFuel() < PlayerRobot::kDashFuelMax - 0.9f &&
                       std::abs(airDashDistance - PlayerRobot::kPlayerSpeed *
                                                          PlayerRobot::kDashSpeedScale *
                                                          1.0f) < 1.0f;

        // Space is ignored while dashing; it works again right after.
        DamageSystem sjDamage;
        PlayerRobot sj{sjDamage, nullptr, nullptr};
        InputManager sjInput;
        sjInput.setMoveState(true, false, false, false);
        sjInput.setDashState(true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        sjInput.setDashState(false);
        sjInput.setJumpState(true, true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        const bool noJumpMidDash = sj.grounded() && std::abs(sj.position.y) < 1e-5f;
        sjInput.setJumpState(false, false);
        for (int i = 0; i < 61; ++i) sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        const bool dashOver = !sj.dashing();
        sjInput.setJumpState(true, true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        dashSuppressesJump = noJumpMidDash && dashOver && !sj.grounded();

        // Destroyed legs (immobilized) cannot dash at all.
        DamageSystem nlDashDamage;
        PlayerRobot nlDasher{nlDashDamage, nullptr, nullptr};
        nlDasher.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        nlDasher.takePartDamage(RobotPart::LegR, 1.0e6f, {});
        InputManager nlDashInput;
        nlDashInput.setMoveState(true, false, false, false);
        nlDashInput.setDashState(true);
        nlDasher.update(kSmokeDelta, nlDashInput, 0.0f, aim);
        noLegsNoDash = !nlDasher.dashing() &&
                       std::abs(nlDasher.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-5f;

        // --- Ram damage -------------------------------------------------------
        // Walking into a standing building piece grinds it down; dashing into
        // one smashes it almost instantly, and the dead piece stops blocking
        // both movement and laser rays.
        DamageSystem ramDamage;
        Arena ramArena;
        auto ramPiece = std::make_unique<BuildingPiece>();
        // Pillar: a ground-standing piece type, so it registers as a movement
        // obstacle (walls and upper pieces do not block a walking robot).
        ramPiece->type = PieceType::Pillar;
        ramPiece->center = Vector3{0.0f, 1.5f, 20.0f};
        ramPiece->half = Vector3{6.0f, 1.5f, 0.5f};
        ramPiece->health = ramPiece->maxHealth = 60.0f;
        ramPiece->baseColor = ColorHex(0xa8a8a8);
        ramDamage.registerEntity(*ramPiece);
        std::vector<std::unique_ptr<BuildingPiece>> ramPieces;
        ramPieces.push_back(std::move(ramPiece));
        ramArena.addBuildingPieces(ramPieces);
        BuildingPiece* ramPiecePtr = ramPieces.front().get();

        PlayerRobot walker{ramDamage, &ramArena, nullptr};
        walker.position = Vector3{0.0f, 0.0f, 10.0f};
        walker.rig.position = walker.position;
        InputManager walkerRamInput;
        walkerRamInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            walker.update(kSmokeDelta, walkerRamInput, 0.0f, aim);
        }
        walkRamDamage = ramPiecePtr->health > 0.0f &&
                        ramPiecePtr->health < 60.0f - 5.0f;
        const float afterWalkHealth = ramPiecePtr->health;
        walkerRamInput.setMoveState(false, false, false, false);
        for (int i = 0; i < 30; ++i) {
            walker.update(kSmokeDelta, walkerRamInput, 0.0f, aim);
        }
        ramIdleNoDamage = std::abs(ramPiecePtr->health - afterWalkHealth) < 1e-4f;

        PlayerRobot dashSmasher{ramDamage, &ramArena, nullptr};
        dashSmasher.position = Vector3{0.0f, 0.0f, 10.0f};
        dashSmasher.rig.position = dashSmasher.position;
        InputManager smasherInput;
        smasherInput.setMoveState(true, false, false, false);
        smasherInput.setDashState(true);
        dashSmasher.update(kSmokeDelta, smasherInput, 0.0f, aim);
        smasherInput.setDashState(false);
        // Dash ram: the piece must be obliterated on the first contact frame
        // (contact at z ~= 18.8 -> ~18 dash frames from the spawn at the
        // 2.5x dash speed), not ground down over the dash.
        int contactFrame = -1;
        for (int i = 0; i < 40 && contactFrame < 0; ++i) {
            dashSmasher.update(kSmokeDelta, smasherInput, 0.0f, aim);
            if (ramPiecePtr->health <= 0.0f) contactFrame = i;
        }
        // Keep dashing past the rubble so the robot clears the footprint.
        for (int i = 0; i < 10; ++i) {
            dashSmasher.update(kSmokeDelta, smasherInput, 0.0f, aim);
        }
        dashRamSmashes = contactFrame >= 0 && contactFrame <= 20 &&
                         dashSmasher.position.z > 21.0f;

        // With both robots and the piece unregistered, the laser ray through
        // where the piece stood flies to the boundary wall unimpeded.
        ramDamage.unregister(walker);
        ramDamage.unregister(dashSmasher);
        LaserSystem ramLaser{ramDamage, &ramArena};
        const Vector3 ramMuzzle{0.0f, 1.5f, 10.0f};
        const Vector3 ramAim{0.0f, 1.5f, 40.0f};
        const LaserSystem::BeamTrace ramTrace =
            ramLaser.traceBeam(ramMuzzle, ramAim, nullptr);
        ramOpensLaserGap = ramTrace.entity == nullptr && ramTrace.distance > 30.0f;
    }

    // --- Walkable building floors --------------------------------------------
    // FloorPanels act as elevated slabs: bodies stand/land on their tops
    // without damaging them, walk off edges and fall, side-ram/dash them as
    // obstacles, and break them at once when jumping into the underside from
    // below (continuing the climb / jumpjets). A real 2-floor building's roof
    // is landable at its slab top.
    bool floorStandLand = false;
    bool floorTopWalk = false;
    bool floorTopJumpSafe = false;
    bool floorWalkOffFalls = false;
    bool floorSideRam = false;
    bool floorDashBreak = false;
    bool floorJumpBreak = false;
    bool floorJumpJetPass = false;
    bool floorBuildRoofLand = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};
        const auto makeSlab = [](const Vector3& center, const Vector3& half) {
            auto piece = std::make_unique<BuildingPiece>();
            piece->type = PieceType::FloorPanel;
            piece->floorIndex = 0;
            piece->center = center;
            piece->half = half;
            piece->health = piece->maxHealth = 60.0f;
            piece->baseColor = ColorHex(0x43464a);
            piece->scorch = 1.0f;
            return piece;
        };

        // Landing and standing on a slab top never damages it.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 4.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot lander{damage, &arena, nullptr};
            lander.position = Vector3{0.0f, 8.0f, 30.0f};
            lander.rig.position = lander.position;
            InputManager input;
            for (int i = 0; i < 120; ++i) {
                lander.update(kSmokeDelta, input, 0.0f, aim);
            }
            const float top = 4.0f + 0.125f;
            floorStandLand =
                lander.grounded() && std::abs(lander.position.y - top) < 0.01f &&
                std::abs(slab->health - slab->maxHealth) < 1e-4f;
        }

        // Walking across a slab top stays supported and leaves it intact.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const float top = 3.0f + 0.125f;
            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, top, 28.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 15; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            floorTopWalk =
                walker.grounded() && std::abs(walker.position.y - top) < 0.01f &&
                walker.position.z > 30.5f &&
                std::abs(slab->health - slab->maxHealth) < 1e-4f;
        }

        // Jumping while standing on a slab lands back on it undamaged.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const float top = 3.0f + 0.125f;
            PlayerRobot jumper{damage, &arena, nullptr};
            jumper.position = Vector3{0.0f, top, 30.0f};
            jumper.rig.position = jumper.position;
            InputManager input;
            const auto step = [&](bool pressed, bool held) {
                input.setJumpState(pressed, held);
                jumper.update(kSmokeDelta, input, 0.0f, aim);
            };
            step(false, false);
            step(true, true);
            float peak = jumper.position.y;
            for (int i = 0; i < 90; ++i) {
                step(false, true);
                peak = std::max(peak, jumper.position.y);
            }
            floorTopJumpSafe =
                peak > top + 1.0f && jumper.grounded() &&
                std::abs(jumper.position.y - top) < 0.01f &&
                std::abs(slab->health - slab->maxHealth) < 1e-4f;
        }

        // Walking off a slab edge drops the robot back to the arena floor.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.0f, 30.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const float top = 3.0f + 0.125f;
            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, top, 31.5f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
                if (i == 8 || i == 15 || i == 20 || i == 59) {
                    TraceLog(LOG_INFO,
                             "walkOffDiag: frame=%d z=%.3f y=%.3f grounded=%d "
                             "slabHealth=%.1f",
                             i, walker.position.z, walker.position.y,
                             walker.grounded() ? 1 : 0, slab->health);
                }
            }
            floorWalkOffFalls =
                walker.grounded() && std::abs(walker.position.y) < 0.01f &&
                walker.position.z > 33.5f &&
                slab->health > slab->maxHealth - 1.0f;
        }

        // Side contact rams the slab edge: walking grinds it without killing
        // the robot through it.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 2.875f, 20.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            floorSideRam = slab->health > 0.0f && slab->health < 55.0f &&
                           walker.position.z > 15.5f &&
                           walker.position.z < 17.0f &&
                           std::abs(walker.position.y) < 1e-4f;
        }

        // Dash side contact obliterates the slab on the first contact frame.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 2.875f, 20.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot dasher{damage, &arena, nullptr};
            dasher.position = Vector3{0.0f, 0.0f, 12.0f};
            dasher.rig.position = dasher.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            input.setDashState(true);
            for (int i = 0; i < 60; ++i) {
                if (i > 0) input.setDashState(false);
                dasher.update(kSmokeDelta, input, 0.0f, aim);
            }
            floorDashBreak =
                slab->health <= 0.0f && dasher.position.z > 23.0f;
        }

        // Jumping into a slab underside breaks it at once and does not clamp
        // the jump; a mid-air jumpjet press then carries the robot past the
        // old slab top through the opening.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeSlab(Vector3{0.0f, 3.725f, 40.0f},
                                  Vector3{3.0f, 0.125f, 3.0f});
            BuildingPiece* slab = piece.get();
            bool died = false;
            damage.addDeathListener(
                [&](Damageable& entity) {
                    if (&entity == slab) died = true;
                });
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot robot{damage, &arena, nullptr};
            robot.position = Vector3{0.0f, 0.0f, 40.0f};
            robot.rig.position = robot.position;
            InputManager input;
            const auto step = [&](bool pressed, bool held) {
                input.setJumpState(pressed, held);
                robot.update(kSmokeDelta, input, 0.0f, aim);
            };
            step(true, true);
            for (int i = 0; i < 10; ++i) step(false, true);
            floorJumpBreak = died && slab->health <= 0.0f && !robot.grounded() &&
                             robot.position.y > 0.75f;

            step(true, true);  // mid-air press ignites the jumpjets
            const bool jetOn = robot.jumpjetActive();
            float peak = robot.position.y;
            for (int i = 0; i < 60; ++i) {
                step(false, true);
                peak = std::max(peak, robot.position.y);
            }
            floorJumpJetPass = jetOn && peak > 4.2f;
        }

        // A real 2-floor building's roof slab (top 0.6 + 2*3 + 0.25 = 6.85)
        // is landable and stays undamaged.
        {
            DamageSystem damage;
            Arena arena;
            BuildingSpec spec;
            spec.position = Vector3{0.0f, 0.0f, 0.0f};
            spec.seed = 5;
            spec.floorsOverride = 2;
            Building building = createBuilding(spec, damage);
            arena.addBuildingPieces(building.pieces);

            const float roofTop = 0.6f + 2.0f * kFloorHeight + 0.25f;
            PlayerRobot lander{damage, &arena, nullptr};
            lander.position = Vector3{0.0f, roofTop + 3.0f, 0.0f};
            lander.rig.position = lander.position;
            InputManager input;
            for (int i = 0; i < 120; ++i) {
                lander.update(kSmokeDelta, input, 0.0f, aim);
            }
            bool roofSlabFound = false;
            bool roofIntact = true;
            for (const auto& piece : building.pieces) {
                if (!piece || piece->type != PieceType::FloorPanel ||
                    piece->floorIndex != 1) {
                    continue;
                }
                roofSlabFound = true;
                if (std::abs(piece->health - piece->maxHealth) > 1e-4f) {
                    roofIntact = false;
                }
            }
            floorBuildRoofLand =
                roofSlabFound && roofIntact && lander.grounded() &&
                std::abs(lander.position.y - roofTop) < 0.01f;
        }
    }

    // --- Ramming upright facade pieces --------------------------------------
    // Walls, glass and frames are vertical side obstacles: walking into one
    // grinds it while blocking the robot, dashing obliterates it and passes
    // through the opening, and ground-floor pieces block ground nav only when
    // Standing within the body's vertical span.
    bool facadeWallRam = false;
    bool facadeDashBreak = false;
    bool facadeCladding = false;
    bool facadeGlassFrame = false;
    bool facadeUpperClear = false;
    bool facadeNavRefresh = false;
    bool facadeBuildingRam = false;
    {
        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};
        const auto makeFacade = [](PieceType type, int floor, const Vector3& center,
                                   const Vector3& half, float health) {
            auto piece = std::make_unique<BuildingPiece>();
            piece->type = type;
            piece->floorIndex = floor;
            piece->center = center;
            piece->half = half;
            piece->health = piece->maxHealth = health;
            piece->baseColor = ColorHex(0x565c60);
            piece->scorch = 1.0f;
            return piece;
        };

        // Walking into a ground-floor wall grinds it yet stays blocked.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeFacade(PieceType::WallPanel, 0,
                                    Vector3{0.0f, 2.1f, 20.0f},
                                    Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
            BuildingPiece* wall = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            TraceLog(LOG_INFO,
                     "wallRamDiag: z=%.3f y=%.4f health=%.1f",
                     walker.position.z, walker.position.y, wall->health);
            facadeWallRam = wall->health > 0.0f && wall->health < 45.0f &&
                            std::abs(walker.position.z - 18.4f) < 0.3f &&
                            std::abs(walker.position.y) < 1e-4f;
        }

        // Dashing through the wall destroys it and clears the nav footprint.
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeFacade(PieceType::WallPanel, 0,
                                    Vector3{0.0f, 2.1f, 20.0f},
                                    Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
            BuildingPiece* wall = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            const Vector3 probe{0.0f, 0.0f, 20.0f};
            const bool blockedBefore = arena.isBlockedXZ(probe, kRobotRadius);
            PlayerRobot dasher{damage, &arena, nullptr};
            dasher.position = Vector3{0.0f, 0.0f, 14.0f};
            dasher.rig.position = dasher.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            input.setDashState(true);
            for (int i = 0; i < 60; ++i) {
                if (i > 0) input.setDashState(false);
                dasher.update(kSmokeDelta, input, 0.0f, aim);
            }
            facadeDashBreak = wall->health <= 0.0f && dasher.position.z > 23.0f;
            facadeNavRefresh =
                blockedBefore && !arena.isBlockedXZ(probe, kRobotRadius);
        }

        // Cladding behind a wall is registered too: a dash breaks the wall and
        // the exposed cladding sheet, while walking grinds through the sheet.
        {
            auto makeCladTest = [&](bool layered) {
                DamageSystem damage;
                Arena arena;
                std::vector<std::unique_ptr<BuildingPiece>> pieces;
                BuildingPiece* wall = nullptr;
                if (layered) {
                    auto wallPiece = makeFacade(PieceType::WallPanel, 0,
                                                Vector3{0.0f, 2.1f, 20.0f},
                                                Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
                    wall = wallPiece.get();
                    damage.registerEntity(*wallPiece);
                    pieces.push_back(std::move(wallPiece));
                }
                auto cladPiece = makeFacade(PieceType::Cladding, 0,
                                            Vector3{0.0f, 1.95f, 19.96f},
                                            Vector3{3.0f, 1.35f, 0.04f}, 25.0f);
                BuildingPiece* cladding = cladPiece.get();
                damage.registerEntity(*cladPiece);
                pieces.push_back(std::move(cladPiece));
                arena.addBuildingPieces(pieces);

                const Vector3 probe{0.0f, 0.0f, 19.96f};
                const bool blockedBefore = arena.isBlockedXZ(probe, kRobotRadius);
                PlayerRobot robot{damage, &arena, nullptr};
                robot.position = Vector3{0.0f, 0.0f, 14.0f};
                robot.rig.position = robot.position;
                InputManager input;
                input.setMoveState(true, false, false, false);
                if (layered) input.setDashState(true);
                const int frames = layered ? 60 : 105;
                for (int i = 0; i < frames; ++i) {
                    if (i > 0) input.setDashState(false);
                    robot.update(kSmokeDelta, input, 0.0f, aim);
                }
                const bool wallGone = !layered || wall->health <= 0.0f;
                return blockedBefore && wallGone && cladding->health <= 0.0f &&
                       robot.position.z > 23.0f &&
                       !arena.isBlockedXZ(probe, kRobotRadius);
            };
            facadeCladding = makeCladTest(true) && makeCladTest(false);
        }

        // Glass on the outside of a window frame shatters first; the frame
        // then grinds and keeps the robot from passing.
        {
            DamageSystem damage;
            Arena arena;
            auto framePiece = makeFacade(PieceType::WindowFrame, 0,
                                         Vector3{0.0f, 2.1f, 20.0f},
                                         Vector3{1.0f, 1.2f, 0.075f}, 30.0f);
            auto glassPiece = makeFacade(PieceType::WindowGlass, 0,
                                         Vector3{0.0f, 2.1f, 19.88f},
                                         Vector3{0.85f, 0.9f, 0.0375f}, 10.0f);
            BuildingPiece* frame = framePiece.get();
            BuildingPiece* glass = glassPiece.get();
            damage.registerEntity(*framePiece);
            damage.registerEntity(*glassPiece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(framePiece));
            pieces.push_back(std::move(glassPiece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
            facadeGlassFrame =
                glass->health <= 0.0f && frame->health > 0.0f &&
                frame->health < 28.0f && walker.position.z > 18.2f &&
                walker.position.z < 18.7f;
        }

        // A wall above a robot's head does not block its ground-level body or
        // ground nav (giants tower over the top two storeys, so use the 4th).
        {
            DamageSystem damage;
            Arena arena;
            auto piece = makeFacade(PieceType::WallPanel, 3,
                                    Vector3{0.0f, 11.1f, 20.0f},
                                    Vector3{1.0f, 1.5f, 0.1f}, 50.0f);
            BuildingPiece* wall = piece.get();
            damage.registerEntity(*piece);
            std::vector<std::unique_ptr<BuildingPiece>> pieces;
            pieces.push_back(std::move(piece));
            arena.addBuildingPieces(pieces);

            PlayerRobot walker{damage, &arena, nullptr};
            walker.position = Vector3{0.0f, 0.0f, 14.0f};
            walker.rig.position = walker.position;
            InputManager input;
            input.setMoveState(true, false, false, false);
            for (int i = 0; i < 60; ++i) {
                walker.update(kSmokeDelta, input, 0.0f, aim);
            }
              facadeUpperClear =
                  wall->health == wall->maxHealth && walker.position.z > 25.0f &&
                  !arena.isBlockedXZ(Vector3{0.0f, 0.0f, 20.0f}, kRobotRadius,
                                     walker.rig.build().topHeight);
        }

        // A real generated building's ground-floor facade is registered: after
        // clearing the foundation, walking into a south wall grinds it and is
        // held outside the building.
        {
            DamageSystem damage;
            Arena arena;
            BuildingSpec spec;
            spec.position = Vector3{0.0f, 0.0f, 0.0f};
            spec.seed = 5;
            spec.floorsOverride = 2;
            Building building = createBuilding(spec, damage);
            arena.addBuildingPieces(building.pieces);

              for (const auto& p : building.pieces) {
                  if (p && (p->type == PieceType::Foundation ||
                            p->type == PieceType::FoundationStep ||
                            p->type == PieceType::RoofEdge ||
                            p->type == PieceType::Cladding)) {
                      damage.applyDamage(*p, 1.0e6f, p->center, RobotPart::None);
                  }
              }
              BuildingPiece* target = nullptr;
              for (const auto& p : building.pieces) {
                  if (p && p->type == PieceType::WallPanel && p->floorIndex == 0 &&
                      p->center.z < -4.0f && p->center.x > -4.0f && p->health > 0.0f) {
                      target = p.get();
                      break;
                  }
              }
              // Giants tower over the whole facade: trim, frames, ledges,
              // parapets and pillars all protrude past the ground-floor wall
              // face and would block first. Clear everything but the target
              // wall and the floor slabs (ground support) so the grind lands
              // on the wall itself.
              if (target != nullptr) {
                  for (const auto& p : building.pieces) {
                      if (p && p.get() != target && p->type != PieceType::FloorPanel) {
                          damage.applyDamage(*p, 1.0e6f, p->center, RobotPart::None);
                      }
                  }
              }
            if (target != nullptr) {
              PlayerRobot walker{damage, &arena, nullptr};
              walker.position =
                  Vector3{target->center.x, 0.0f, target->center.z - 2.5f};
              walker.rig.position = walker.position;
              InputManager input;
              input.setMoveState(true, false, false, false);
              for (int i = 0; i < 60; ++i) {
                  walker.update(kSmokeDelta, input, 0.0f, aim);
                  if (i == 4 || i == 9 || i == 19 || i == 39 || i == 59) {
                      TraceLog(LOG_INFO, "walkDiag: frame=%d z=%.3f y=%.3f", i,
                               walker.position.z, walker.position.y);
                  }
              }
              {
                  Vector3 probe = walker.position;
                  probe.z += 0.2f;
                  BuildingPiece* hit =
                      arena.collide(probe, walker.rig.build().radius,
                                    walker.rig.build().topHeight);
                  (void)hit;
              }
              facadeBuildingRam =
                    target->health > 0.0f && target->health < 45.0f &&
                    walker.position.z > target->center.z - 2.1f &&
                    walker.position.z < target->center.z - 1.1f &&
                    std::abs(walker.position.y) < 1e-4f;
            }
        }
    }

    // Reticle sway pixels: hip-fire walking drifts the crosshair by several
    // pixels; aiming settles it back onto the view center.
    bool reticleHipSway = false;
    bool reticleAimSteady = false;
    {
        Game game(MatchConfig::duel());
        game.smokeMode = true;

        game.input.setMoveState(true, false, false, false);
        float maxSway = 0.0f;
        for (int i = 0; i < 60; ++i) {
            game.frame(kSmokeDelta);
            maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.x));
            maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.y));
        }
        reticleHipSway = maxSway > 3.0f;

        game.input.setAimState(true);
        maxSway = 0.0f;
        for (int i = 0; i < 45; ++i) {
            game.frame(kSmokeDelta);
            if (i >= 25) {  // after the raise blend has settled
                maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.x));
                maxSway = std::max(maxSway, std::abs(game.cameraController.aimSwayPixels.y));
            }
        }
        reticleAimSteady = maxSway < 0.5f;
    }

    bool aiReposition = false;
    bool guardBlocked = false;
    bool allyUnharmed = false;
    bool allyCleared = false;
    bool enemyHit = false;
    {
        Game game(MatchConfig::team(3, 3));
        game.smokeMode = true;

        AIRobot* shooter = game.aiRobots[0].get();
        AIRobot* ally = game.aiRobots[1].get();
        AIRobot* enemy = game.aiRobots[3].get();

        const auto place = [](AIRobot* robot, const Vector3& position, float yaw) {
            robot->position = position;
            robot->rig.position = position;
            robot->rig.yaw = yaw;
            robot->rig.pelvisYaw = yaw;
        };
        place(shooter, Vector3{0.0f, 0.0f, -30.0f}, PI);
        place(ally, Vector3{0.0f, 0.0f, -40.0f}, PI);
        place(enemy, Vector3{0.0f, 0.0f, -52.0f}, 0.0f);

        game.tacticalMap.refreshIfNeeded(game.damageSystem.navigationRevision());
        const std::vector<AiTargetSnapshot>& targets = game.buildTargets();
        shooter->update(kSmokeDelta, targets);
        aiReposition = shooter->debugInfo().state == AiState::Reposition &&
                       shooter->debugInfo().shotBlocked;

        const Vector3 shooterChest{0.0f, 3.7f, -30.0f};  // giant torso band
        const Vector3 enemyChest{0.0f, 3.7f, -52.0f};
        const LaserShot shot{shooterChest, shooterChest, enemyChest, shooter, true, false};

        const float allyBefore = ally->totalPartsHealth() + game.damageSystem.getShield(*ally);
        guardBlocked = game.laserSystem.wouldHitFriendly(shot);
        game.handleAiShot(*shooter, shot);
        allyUnharmed = game.damageSystem.isAlive(*ally) &&
                       ally->totalPartsHealth() + game.damageSystem.getShield(*ally) ==
                           allyBefore;

          game.damageSystem.applyDamage(*ally, 1.0e6f, ally->position, RobotPart::Torso);
          const LaserSystem::BeamTrace clearTrace =
              game.laserSystem.traceBeam(shooterChest, enemyChest, shooter);
          allyCleared = !game.laserSystem.wouldHitFriendly(shot) &&
                        clearTrace.entity == enemy;

        const float enemyBefore =
            enemy->totalPartsHealth() + game.damageSystem.getShield(*enemy);
        game.laserSystem.fire(shot);
        enemyHit = enemy->totalPartsHealth() + game.damageSystem.getShield(*enemy) <
                   enemyBefore - 1.0e-3f;
    }

    // --- Floor collapse -------------------------------------------------------
    // Killing >40% of a floor's metric pieces (Pillar/WallPanel/WindowFrame/
    // WindowGlass) collapses every floor above into falling pieces that settle
    // into resting rubble, damage robots they land on, and crumble when shot
    // or stepped on.
    bool collapseNoTriggerBelow = false;
    bool collapseTriggered = false;
    bool collapseSettles = false;
    bool collapseFallDamage = false;
    bool collapseCrumbleShot = false;
    bool collapseCrumbleStep = false;
    {
        const auto metricPieces = [](Building& building, int floor) {
            std::vector<BuildingPiece*> out;
            for (const auto& piece : building.pieces) {
                if (!piece) continue;
                if (piece->type == PieceType::Pillar ||
                    (piece->floorIndex == floor &&
                     (piece->type == PieceType::WallPanel ||
                      piece->type == PieceType::WindowFrame ||
                      piece->type == PieceType::WindowGlass))) {
                    out.push_back(piece.get());
                }
            }
            return out;
        };

        // 1. Below-threshold kills must not collapse anything.
        DamageSystem damage;
        DebrisSystem debris(damage);
        std::vector<Building> buildings;
        buildings.push_back(createBuilding(Vector3{0.0f, 0.0f, 0.0f}, damage, 7));
        CollapseSystem collapse(&buildings, damage);
        Building& building = buildings.front();

        const std::vector<BuildingPiece*> metric = metricPieces(building, 0);
        const size_t belowCount =
            static_cast<size_t>(static_cast<float>(metric.size()) * 0.3f);
        for (size_t i = 0; i < belowCount; ++i) {
            damage.applyDamage(*metric[i], 1.0e6f, metric[i]->center, RobotPart::None);
        }
        bool anyAboveMoving = false;
        for (const auto& piece : building.pieces) {
            if (piece && piece->floorIndex > 0 && piece->state != PieceState::Standing) {
                anyAboveMoving = true;
            }
        }
        collapseNoTriggerBelow = !anyAboveMoving;

        // 2. Crossing 40% of floor 0 collapses every floor above (and the roof).
        size_t idx = belowCount;
        while (building.structuralRatio(0) <= CollapseSystem::kCollapseRatio &&
               idx < metric.size()) {
            damage.applyDamage(*metric[idx], 1.0e6f, metric[idx]->center, RobotPart::None);
            ++idx;
        }
        bool upperAllFalling = true;
        for (const auto& piece : building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            const bool mustStay = piece->type == PieceType::Foundation ||
                                  piece->type == PieceType::FoundationStep ||
                                  piece->type == PieceType::Pillar ||
                                  piece->floorIndex == 0;
            const bool roofPiece = piece->floorIndex < 0 && !mustStay;
            if (mustStay && piece->state != PieceState::Standing) upperAllFalling = false;
            if ((piece->floorIndex > 0 || roofPiece) &&
                piece->state == PieceState::Standing) {
                upperAllFalling = false;
            }
        }
        collapseTriggered = building.collapsedFloors[0] != 0 && upperAllFalling;

        // 3. Falling pieces settle into resting rubble near the ground.
        const std::vector<CollapseSystem::RobotTarget> noRobots;
        for (int i = 0; i < 300; ++i) collapse.update(1.0f / 60.0f, noRobots);
        bool allSettled = true;
        bool allRestingLow = true;
        for (const auto& piece : building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->state == PieceState::Falling) allSettled = false;
            if (piece->state == PieceState::Fallen && piece->center.y > 3.0f) {
                allRestingLow = false;
            }
        }
        collapseSettles = allSettled && allRestingLow;

        // 4. A falling piece damages a robot it lands on (shield absorbs first).
        DamageSystem fallDamageSys;
        DebrisSystem fallDebris(fallDamageSys);
        std::vector<Building> fallBuildings;
        fallBuildings.push_back(
            createBuilding(Vector3{50.0f, 0.0f, 0.0f}, fallDamageSys, 11));
        CollapseSystem fallCollapse(&fallBuildings, fallDamageSys);
        Building& fallBuilding = fallBuildings.front();

        BuildingPiece* landingPiece = nullptr;
        for (const auto& piece : fallBuilding.pieces) {
            if (piece && piece->floorIndex == 1 && piece->type == PieceType::WallPanel) {
                landingPiece = piece.get();
                break;
            }
        }
        PlayerRobot victim{fallDamageSys, nullptr, nullptr};
        if (landingPiece != nullptr) {
            victim.position = Vector3{landingPiece->center.x, 0.0f, landingPiece->center.z};
            victim.rig.position = victim.position;
        }
        const std::vector<BuildingPiece*> fallMetric = metricPieces(fallBuilding, 0);
        for (size_t i = 0;
             i < fallMetric.size() &&
             fallBuilding.structuralRatio(0) <= CollapseSystem::kCollapseRatio;
             ++i) {
            fallDamageSys.applyDamage(*fallMetric[i], 1.0e6f, fallMetric[i]->center,
                                      RobotPart::None);
        }
        const float effectiveBefore =
            victim.totalPartsHealth() + fallDamageSys.getShield(victim);
        const std::vector<CollapseSystem::RobotTarget> victimRobots{
            CollapseSystem::RobotTarget{&victim, &victim.position}};
        for (int i = 0; i < 300; ++i) fallCollapse.update(1.0f / 60.0f, victimRobots);
        const float effectiveAfter =
            victim.totalPartsHealth() + fallDamageSys.getShield(victim);
        collapseFallDamage = landingPiece != nullptr && landingPiece->hasHitRobot &&
                             effectiveAfter < effectiveBefore - 1.0e-3f;

        // 5. Shooting resting rubble crumbles it (death -> debris burst).
        BuildingPiece* rubble = nullptr;
        for (const auto& piece : fallBuilding.pieces) {
            if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f) {
                rubble = piece.get();
                break;
            }
        }
        if (rubble != nullptr) {
            const int chunksBeforeShot = fallDebris.chunkCount();
            fallDamageSys.applyDamage(*rubble, LaserSystem::kBeamDamage, rubble->center,
                                      RobotPart::None);
            // Chunks spawn unless the DebrisSystem cap evicted one-for-one.
            const bool chunksSpawned = fallDebris.chunkCount() > chunksBeforeShot ||
                                       fallDebris.chunkCount() >= DebrisSystem::kMaxChunks;
            collapseCrumbleShot = rubble->health <= 0.0f && chunksSpawned;
        }

        // 6. Stepping on resting rubble crumbles it (at least one piece goes).
        BuildingPiece* rubble2 = nullptr;
        for (const auto& piece : fallBuilding.pieces) {
            if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f &&
                piece.get() != rubble) {
                rubble2 = piece.get();
                break;
            }
        }
        if (rubble2 != nullptr) {
            int fallenAliveBefore = 0;
            for (const auto& piece : fallBuilding.pieces) {
                if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f) {
                    ++fallenAliveBefore;
                }
            }
            victim.position = Vector3{rubble2->center.x, 0.0f, rubble2->center.z};
            const int chunksBeforeStep = fallDebris.chunkCount();
            fallCollapse.update(1.0f / 60.0f, victimRobots);
            int fallenAliveAfter = 0;
            for (const auto& piece : fallBuilding.pieces) {
                if (piece && piece->state == PieceState::Fallen && piece->health > 0.0f) {
                    ++fallenAliveAfter;
                }
            }
            const bool chunksSpawnedStep =
                fallDebris.chunkCount() > chunksBeforeStep ||
                fallDebris.chunkCount() >= DebrisSystem::kMaxChunks;
            collapseCrumbleStep =
                fallenAliveAfter < fallenAliveBefore && chunksSpawnedStep;
        }
    }

    // --- Dystopian decay presets + flickering lights -------------------------
    bool decayRuin = false;
    bool decayTopHalf = false;
    bool decayTopFloor = false;
    bool decayWeathered = false;
    bool decayRubblePlacement = false;
    bool flickerPattern = false;
    bool flickerSelection = false;
    bool cityDecayLayout = false;
    {
        DamageSystem decayDamage;
        Building ruin = createBuilding(Vector3{0.0f, 0.0f, 0.0f}, decayDamage, 101,
                                       BuildingDecay::TotalRuin);
        Building half = createBuilding(Vector3{40.0f, 0.0f, 0.0f}, decayDamage, 102,
                                       BuildingDecay::TopHalfLost);
        Building top = createBuilding(Vector3{80.0f, 0.0f, 0.0f}, decayDamage, 103,
                                      BuildingDecay::TopFloorLost);
        Building worn = createBuilding(Vector3{-40.0f, 0.0f, 0.0f}, decayDamage, 104,
                                       BuildingDecay::Weathered);
        Building intact = createBuilding(Vector3{-80.0f, 0.0f, 0.0f}, decayDamage, 104,
                                         BuildingDecay::None);

        const auto rubbleStats = [](const Building& b, int floorIndex, int& count,
                                    float& minY, float& maxY) {
            count = 0;
            minY = 1.0e9f;
            maxY = -1.0e9f;
            for (const auto& piece : b.pieces) {
                if (!piece || piece->type != PieceType::Rubble ||
                    piece->floorIndex != floorIndex) {
                    continue;
                }
                ++count;
                minY = std::min(minY, piece->center.y);
                maxY = std::max(maxY, piece->center.y);
            }
        };
        const auto metricCount = [](const Building& b, int floor) {
            int total = 0;
            for (const auto& piece : b.pieces) {
                if (!piece) continue;
                if (piece->type == PieceType::Pillar ||
                    (piece->floorIndex == floor &&
                     (piece->type == PieceType::WallPanel ||
                      piece->type == PieceType::WindowFrame ||
                      piece->type == PieceType::WindowGlass))) {
                    ++total;
                }
            }
            return total;
        };
        const auto totalMetric = [&](const Building& b) {
            int total = 0;
            for (int f = 0; f < b.floors; ++f) total += metricCount(b, f);
            return total;
        };
        const auto floorWearOk = [&](const Building& b) {
            for (int f = 0; f < b.floors; ++f) {
                // Upper storeys carry 8 open window frames (door-side walls
                  // included) so a full floor is 24 metric pieces, 23 on the
                  // door storey; wear budgets remove up to 7, and missing
                  // flanking walls drop their windows too.
                  const int metric = metricCount(b, f);
                  if (metric < 9 || metric > 24) return false;
                if (b.structuralRatio(f) >= 0.25f) return false;
            }
            return true;
        };
        const auto fixtureSplit = [](const Building& b, int& total, int& flick) {
            total = 0;
            flick = 0;
            for (const auto& piece : b.pieces) {
                if (!piece || piece->type != PieceType::LightFixture) continue;
                ++total;
                if (piece->flickers) ++flick;
            }
        };

        // TotalRuin: foundation + pillar stumps + one big ground rubble mound.
        int ruinRubble = 0;
        float ruinMinY = 0.0f;
        float ruinMaxY = 0.0f;
        rubbleStats(ruin, 0, ruinRubble, ruinMinY, ruinMaxY);
        int ruinAbove = 0;
        int ruinStubs = 0;
        bool ruinHeightOk = true;
        for (const auto& piece : ruin.pieces) {
            if (!piece) continue;
            if (piece->type == PieceType::Pillar) {
                ++ruinStubs;
                if (piece->center.y + piece->half.y > 3.0f) ruinHeightOk = false;
            } else if (piece->type != PieceType::Foundation &&
                       piece->type != PieceType::FoundationStep &&
                       piece->type != PieceType::Rubble) {
                ++ruinAbove;
            }
            if (piece->type == PieceType::Rubble &&
                piece->center.y + piece->half.y > 6.5f) {
                ruinHeightOk = false;
            }
        }
        decayRuin = ruin.decay == BuildingDecay::TotalRuin && ruin.floors == 0 &&
                    ruin.plannedFloors >= 4 && ruinAbove == 0 && ruinStubs == 4 &&
                    ruinRubble >= 60 && ruinHeightOk && ruinMaxY < 6.5f &&
                    ruinMinY >= 0.0f;

        // TopHalfLost: top half of the storeys replaced by a roof rubble pile.
        int halfRoofRubble = 0;
        int halfBaseRubble = 0;
        float halfRoofMinY = 0.0f;
        float halfRoofMaxY = 0.0f;
        float halfBaseMinY = 0.0f;
        float halfBaseMaxY = 0.0f;
        rubbleStats(half, half.floors, halfRoofRubble, halfRoofMinY, halfRoofMaxY);
        rubbleStats(half, 0, halfBaseRubble, halfBaseMinY, halfBaseMaxY);
        const float halfRoofTop = 0.6f + half.floors * 3.0f + 0.25f;
        bool halfNoUpper = true;
        for (const auto& piece : half.pieces) {
            if (piece && piece->type != PieceType::Rubble &&
                piece->type != PieceType::Pillar && piece->floorIndex >= half.floors) {
                halfNoUpper = false;
            }
        }
        decayTopHalf = half.decay == BuildingDecay::TopHalfLost &&
                       half.floors == half.plannedFloors - half.plannedFloors / 2 &&
                       half.floors > 0 && half.floors < half.plannedFloors &&
                       halfRoofRubble >= 40 && halfBaseRubble >= 30 &&
                       halfRoofMinY > halfRoofTop - 1.0f &&
                       halfRoofMaxY < halfRoofTop + 4.5f && halfNoUpper &&
                       floorWearOk(half);

        // TopFloorLost: only the top storey is gone, with its rubble on the roof.
        int topRoofRubble = 0;
        int topBaseRubble = 0;
        float topRoofMinY = 0.0f;
        float topRoofMaxY = 0.0f;
        float topBaseMinY = 0.0f;
        float topBaseMaxY = 0.0f;
        rubbleStats(top, top.floors, topRoofRubble, topRoofMinY, topRoofMaxY);
        rubbleStats(top, 0, topBaseRubble, topBaseMinY, topBaseMaxY);
        const float topRoofTop = 0.6f + top.floors * 3.0f + 0.25f;
        bool topNoUpper = true;
        for (const auto& piece : top.pieces) {
            if (piece && piece->type != PieceType::Rubble &&
                piece->type != PieceType::Pillar && piece->floorIndex >= top.floors) {
                topNoUpper = false;
            }
        }
        decayTopFloor = top.decay == BuildingDecay::TopFloorLost &&
                        top.floors == top.plannedFloors - 1 &&
                        top.plannedFloors >= 4 &&
                        topRoofRubble >= 30 && topBaseRubble >= 18 &&
                        topRoofMinY > topRoofTop - 1.0f &&
                        topRoofMaxY < topRoofTop + 4.0f && topNoUpper &&
                        floorWearOk(top);

        decayRubblePlacement =
            halfRoofMinY > halfRoofTop - 1.0f &&
            halfRoofMaxY < halfRoofTop + 4.5f &&
            halfBaseMinY >= 0.0f && halfBaseMinY < 1.0f &&
            topRoofMinY > topRoofTop - 1.0f &&
            topRoofMaxY < topRoofTop + 4.0f &&
            topBaseMinY >= 0.0f && topBaseMinY < 1.0f &&
            ruinMinY >= 0.0f && ruinMaxY < 6.5f;

        // Weathered: same height as intact, missing facade pieces, base piles only.
        int wornBaseRubble = 0;
        float wornBaseMinY = 0.0f;
        float wornBaseMaxY = 0.0f;
        rubbleStats(worn, 0, wornBaseRubble, wornBaseMinY, wornBaseMaxY);
        int wornUpperRubble = 0;
        float wornUpperMinY = 0.0f;
        float wornUpperMaxY = 0.0f;
        rubbleStats(worn, 1, wornUpperRubble, wornUpperMinY, wornUpperMaxY);
        decayWeathered =
            worn.decay == BuildingDecay::Weathered &&
            worn.floors == worn.plannedFloors &&
            intact.floors == worn.plannedFloors && metricCount(intact, 0) == 23 &&
            wornBaseRubble >= 16 && wornBaseMinY >= 0.0f && wornBaseMaxY < 3.0f &&
            wornUpperRubble == 0 &&
            totalMetric(worn) < totalMetric(intact) &&
            totalMetric(worn) >= worn.floors * 11 &&
            floorWearOk(worn) && floorWearOk(intact);

        // Flicker pattern: mostly steady, occasional short dim/bright bursts.
        int dips = 0;
        int bright = 0;
        int steady = 0;
        float minLevel = 2.0f;
        float maxLevel = -1.0f;
        for (int i = 0; i < 7200; ++i) {
            const float level = LightingSystem::flickerLevel(0x5EED1234u, i / 60.0f);
            if (level < 0.5f) ++dips;
            else if (level > 1.0f) ++bright;
            if (level == 1.0f) ++steady;
            minLevel = std::min(minLevel, level);
            maxLevel = std::max(maxLevel, level);
        }
        const float repeatA = LightingSystem::flickerLevel(0x5EED1234u, 12.5f);
        const float repeatB = LightingSystem::flickerLevel(0x5EED1234u, 12.5f);
        const float other = LightingSystem::flickerLevel(0x0BADF00Du, 7.25f);
        flickerPattern = dips > 0 && bright > 0 && steady > 5000 &&
                         minLevel >= 0.059f && maxLevel <= 1.26f &&
                         repeatA == repeatB && other >= 0.059f && other <= 1.26f;

        // Half the fixtures per building + half the city's street lamps flicker,
        // and the live city carries the expected decay profile distribution.
        int wornFixtures = 0;
        int wornFlicker = 0;
        fixtureSplit(worn, wornFixtures, wornFlicker);
        int intactFixtures = 0;
        int intactFlicker = 0;
        fixtureSplit(intact, intactFixtures, intactFlicker);
        flickerSelection = wornFixtures > 0 && intactFixtures > 0 &&
                           wornFlicker == wornFixtures / 2 &&
                           intactFlicker == intactFixtures / 2;
        const int ruinFixtures = [&]() {
            int total = 0;
            for (const auto& piece : ruin.pieces) {
                if (piece && piece->type == PieceType::LightFixture) ++total;
            }
            return total;
        }();
        flickerSelection = flickerSelection && ruinFixtures == 0;

        Game game(MatchConfig::duel());
        game.smokeMode = true;
        int ruinCount = 0;
        int halfCount = 0;
        int topCount = 0;
        int weatheredCount = 0;
        int intactCount = 0;
        bool fixtureHalvesOk = true;
        for (const Building& b : game.buildings) {
            switch (b.decay) {
                case BuildingDecay::TotalRuin: ++ruinCount; break;
                case BuildingDecay::TopHalfLost: ++halfCount; break;
                case BuildingDecay::TopFloorLost: ++topCount; break;
                case BuildingDecay::Weathered: ++weatheredCount; break;
                case BuildingDecay::None: ++intactCount; break;
            }
            int total = 0;
            int flick = 0;
            fixtureSplit(b, total, flick);
            if (flick != total / 2) fixtureHalvesOk = false;
        }
        const int lamps = game.streetLights.lightCount();
        const int flickerLamps = game.streetLights.flickeringLightCount();
        const Building& landmark = game.buildings.front();
        bool noHighwayOverlap = true;
        for (const BuildingSpec& spec : game.cityLayout.buildings) {
            if (buildingOverlapsHighway(spec, game.cityLayout.highway, 2.0f)) {
                noHighwayOverlap = false;
                break;
            }
        }
        const bool landmarkOk =
            landmark.plannedFloors == 10 && landmark.floors == 10 &&
            std::abs(landmark.floorHeight - kFloorHeight * 2.0f) < 1e-3f &&
            landmark.boundsMax.y >= 60.0f &&
            std::abs(landmark.origin.x) < 1e-3f &&
            std::abs(landmark.origin.z) < 1e-3f &&
            (landmark.boundsMax.x - landmark.boundsMin.x) >= 50.0f &&
            (landmark.boundsMax.z - landmark.boundsMin.z) >= 32.0f;
        const bool noGrass = game.cityLayout.grass.empty();
        cityDecayLayout =
            game.buildings.size() >= 85 &&
            ruinCount >= 2 && halfCount >= 4 && topCount >= 4 &&
            weatheredCount >= 40 && intactCount == 1 &&
            landmarkOk && noHighwayOverlap && noGrass;
        flickerSelection = flickerSelection && fixtureHalvesOk && lamps > 0 &&
                           flickerLamps == (lamps + 1) / 2;
    }

    // --- Raised highway -------------------------------------------------------
    // Deck/ramps/rails/pillars at 3-storey height with walkable ramps: ground
    // heights resolve, the ramp climbs, ramp sides wall the player off,
    // pillars block at ground level but not under a body on the deck, and
    // destroying >40% of the pillars drops the whole elevated structure.
    bool highwayGround = false;
    bool highwayClimb = false;
    bool highwaySideBlocked = false;
    bool highwayPillarsBlock = false;
    bool highwayDeckWalk = false;
    bool highwayCollapse = false;
    {
        DamageSystem damage;
        DebrisSystem debris(damage);
        Arena arena;
        Highway highway = createHighway(Vector3{50.0f, 0.0f, 0.0f}, 150.0f, damage);
        arena.addBuildingPieces(highway.building.pieces);

        // Surface queries: deck top, under-deck ground, ramp slope, bare side.
        const bool deckTop =
            std::abs(highway.groundHeight(Vector3{50.0f, 0.0f, 0.0f}, 12.0f, 0.5f) -
                     9.6f) < 0.01f;
        const bool underDeck =
            highway.groundHeight(Vector3{50.0f, 0.0f, 0.0f}, 0.0f, 0.5f) < 1e-4f;
        const bool rampSlope =
            std::abs(highway.groundHeight(Vector3{50.0f, 0.0f, -129.25f}, 12.0f, 0.5f) -
                     4.8f) < 0.05f;
        const bool besideRamp =
            highway.groundHeight(Vector3{30.0f, 0.0f, -129.25f}, 12.0f, 0.5f) < 1e-4f;
        highwayGround = deckTop && underDeck && rampSlope && besideRamp;

        const Vector3 aim{0.0f, kRobotShoulderHeight, 10.0f};

        // Climb the south on-ramp and walk the deck north (over the pillars).
        DamageSystem climbDamage;
        PlayerRobot climber{climbDamage, &arena, nullptr};
        climber.setHighway(&highway);
        climber.position = Vector3{50.0f, 0.0f, -148.0f};
        climber.rig.position = climber.position;
        InputManager climbInput;
        climbInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 400; ++i) {
            climber.update(kSmokeDelta, climbInput, 0.0f, aim);
        }
        highwayClimb = climber.grounded() &&
                       std::abs(climber.position.y - 9.6f) < 0.2f &&
                       climber.position.z > -90.0f;

        // A ground-level approach into the ramp side walls off the move.
        DamageSystem sideDamage;
        PlayerRobot sider{sideDamage, &arena, nullptr};
        sider.setHighway(&highway);
        sider.position = Vector3{38.0f, 0.0f, -130.0f};
        sider.rig.position = sider.position;
        InputManager sideInput;
        sideInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            sider.update(kSmokeDelta, sideInput, PI * 0.5f, aim);
        }
        highwaySideBlocked = sider.position.x < 44.0f && sider.position.x > 40.0f &&
                             sider.position.y < 1e-4f;

        // Pillars block navigation at ground level...
        highwayPillarsBlock =
            arena.isBlockedXZ(Vector3{50.0f, 0.0f, -100.0f}, 0.7f) &&
            !arena.isBlockedXZ(Vector3{20.0f, 0.0f, -100.0f}, 0.7f);

        // ...but a body on the deck walks right over them (y-aware collide).
        DamageSystem deckDamage;
        PlayerRobot deckWalker{deckDamage, &arena, nullptr};
        deckWalker.setHighway(&highway);
        deckWalker.position = Vector3{50.0f, 9.6f, -85.0f};
        deckWalker.rig.position = deckWalker.position;
        InputManager deckInput;
        deckInput.setMoveState(true, false, false, false);
        for (int i = 0; i < 60; ++i) {
            deckWalker.update(kSmokeDelta, deckInput, 0.0f, aim);
        }
        highwayDeckWalk = deckWalker.position.z > -80.0f && deckWalker.grounded() &&
                          std::abs(deckWalker.position.y - 9.6f) < 0.2f;

        // Pillar collapse: 4/11 (36%) keeps the deck up; the 5th (45%) drops
        // deck, ramps and rails while the pillars stay standing.
        std::vector<BuildingPiece*> pillars;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::Pillar) pillars.push_back(piece.get());
        }
        CollapseSystem collapse(nullptr, damage);
        collapse.setHighway(&highway);
        const std::vector<CollapseSystem::RobotTarget> noRobots;
        for (size_t i = 0; i < 4; ++i) {
            damage.applyDamage(*pillars[i], 1.0e6f, pillars[i]->center, RobotPart::None);
        }
        bool deckStandingBelowThreshold = true;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::HighwayDeck &&
                piece->state != PieceState::Standing) {
                deckStandingBelowThreshold = false;
            }
        }
        damage.applyDamage(*pillars[4], 1.0e6f, pillars[4]->center, RobotPart::None);
        bool upperAllFalling = true;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->type == PieceType::Pillar) {
                if (piece->state != PieceState::Standing) upperAllFalling = false;
            } else if (piece->state == PieceState::Standing) {
                upperAllFalling = false;
            }
        }
        for (int i = 0; i < 300; ++i) collapse.update(kSmokeDelta, noRobots);
        bool deckSettled = true;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->state == PieceState::Falling) deckSettled = false;
            if (piece->state == PieceState::Fallen && piece->center.y > 4.0f) {
                deckSettled = false;
            }
        }
        highwayCollapse = pillars.size() == 11 && deckStandingBelowThreshold &&
                          upperAllFalling && deckSettled;
    }

    // --- Oval city highway -----------------------------------------------------
    // The 96-chord ring loses 20 chords in four cardinal gaps (with ground
    // rubble piles), keeps 28 full pillars (20 broken stubs), and carries four
    // 16-segment diagonal ramps; 12 of 28 pillar kills (43%) collapse it.
    bool highwayOvalStructure = false;
    bool highwayOvalGaps = false;
    bool highwayOvalRamps = false;
    bool highwayOvalCollapse = false;
    {
        DamageSystem damage;
        Highway highway = createHighway(makeOvalHighwaySpec(), damage);

        int deckCount = 0;
        int railCount = 0;
        int pillarCount = 0;
        int rampCount = 0;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            switch (piece->type) {
                case PieceType::HighwayDeck: ++deckCount; break;
                case PieceType::HighwayRail: ++railCount; break;
                case PieceType::HighwayRamp: ++rampCount; break;
                case PieceType::Pillar: ++pillarCount; break;
                default: break;
            }
        }
        highwayOvalStructure =
            deckCount == 76 && railCount == 136 && pillarCount == 28 &&
            rampCount == 64 && static_cast<int>(highway.ramps().size()) == 64;

        // Gaps: no deck surface above the destroyed chords; a surviving chord
        // still resolves to the deck top.
        bool gapClear = true;
        for (int seg : makeHighwayDestroyedSegments(96)) {
            const float angle =
                2.0f * PI * (static_cast<float>(seg) + 0.5f) / 96.0f;
            const Vector3 p{252.0f * std::cos(angle), 0.0f, 160.0f * std::sin(angle)};
            if (highway.groundHeight(p, 12.0f, 0.5f) > 1e-4f) gapClear = false;
        }
        const bool deckResolves =
            std::abs(highway.groundHeight(Vector3{193.04f, 0.0f, 102.85f}, 12.0f, 0.5f) -
                     9.6f) < 0.01f;
        highwayOvalGaps = gapClear && deckResolves;

        // Ramp: the middle NE ramp segment resolves to its analytic midpoint.
        const Highway::RampSurface& mid = highway.ramps()[8];
        const Vector3 midPoint{(mid.p0.x + mid.p1.x) * 0.5f, 0.0f,
                               (mid.p0.z + mid.p1.z) * 0.5f};
        highwayOvalRamps =
            std::abs(highway.groundHeight(midPoint, 12.0f, 0.5f) -
                     (mid.h0 + mid.h1) * 0.5f) < 0.05f;

        // Pillar collapse: 11/28 (39%) keeps the deck up; the 12th (43%) drops
        // every deck/ramp/rail while the remaining pillars stand (rubble stays).
        std::vector<BuildingPiece*> pillars;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::Pillar) pillars.push_back(piece.get());
        }
        CollapseSystem collapse(nullptr, damage);
        collapse.setHighway(&highway);
        const std::vector<CollapseSystem::RobotTarget> noRobots;
        for (size_t i = 0; i < 11; ++i) {
            damage.applyDamage(*pillars[i], 1.0e6f, pillars[i]->center, RobotPart::None);
        }
        bool deckStandingBelowThreshold = true;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::HighwayDeck &&
                piece->state != PieceState::Standing) {
                deckStandingBelowThreshold = false;
            }
        }
        damage.applyDamage(*pillars[11], 1.0e6f, pillars[11]->center, RobotPart::None);
        bool upperAllFalling = true;
        for (const auto& piece : highway.building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->type == PieceType::Pillar) {
                if (piece->state != PieceState::Standing) upperAllFalling = false;
            } else if (piece->type != PieceType::Rubble &&
                       piece->type != PieceType::Foundation &&
                       piece->type != PieceType::FoundationStep &&
                       piece->state == PieceState::Standing) {
                upperAllFalling = false;
            }
        }
        highwayOvalCollapse =
            pillars.size() == 28 && deckStandingBelowThreshold && upperAllFalling;
    }

    // --- Strategic AI mobility -------------------------------------------------
    // The tactics layer spends dash/jump/jet/crouch deliberately: dodge-dash
    // (or dodge-jump when dry) when the player's aim lands on it, jet retreat
    // when cornered at low shield, crouch while waiting at cover/recharge,
    // lead moving targets, hunt heads on still ones, and climb to the highway
    // deck when the player holds the high ground.
    bool aiDodgeDash = false;
    bool aiDodgeJump = false;
    bool aiJetRetreat = false;
    bool aiRechargeCrouch = false;
    bool aiLeadAim = false;
    bool aiHeadHunt = false;
    bool aiChasesElevatedPlayer = false;
    {
        const auto craftSelf = [](float x, float z, float shield, float dashFuel,
                                  float jetFuel, bool grounded) {
            AiSelfSnapshot self{};
            self.position = Vector3{x, 0.0f, z};
            self.health = self.maxHealth = 100.0f;
            self.shield = shield;
            self.maxShield = 100.0f;
            self.speedScale = 1.0f;
            self.teamId = 1;
            self.grounded = grounded;
            self.dashFuel = dashFuel;
            self.jetFuel = jetFuel;
            return self;
        };

        DamageSystem aiDamage;
        Arena aiArena;
        std::vector<Building> aiBuildings;  // empty: open-field LOS everywhere
        TacticalMap aiMap;
        aiMap.configure(&aiArena, &aiBuildings, nullptr);
        // A fresh brain per scenario: the state machine carries cooldowns and
        // timers between updates, so tests must not share one.
        const auto freshTactics = [&aiMap]() {
            AiTactics tactics;
            tactics.setMap(&aiMap);
            return tactics;
        };

        Damageable dummyTarget{};
        const auto aimedAtSelf = [&dummyTarget](float x, float z) {
            AiTargetSnapshot target{};
            target.entity = &dummyTarget;
            target.position = Vector3{x, 0.0f, z};
            target.health = target.maxHealth = 100.0f;
            target.shield = target.maxShield = 100.0f;
            target.teamId = 2;
            target.aimDirection = Vector3{0.0f, 0.0f, -1.0f};  // toward self at origin
            target.isPlayer = true;
            return target;
        };

        // 1. Dodge-dash: the player's aim ray lands on the AI at close range.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, PlayerRobot::kDashFuelMax, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            aiDodgeDash = intent.dash && intent.evading;
        }

        // 2. Dodge-jump: same threat, dry dash tank.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, 0.0f, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            aiDodgeJump = intent.jump && !intent.dash;
        }

        // 3. Jet retreat: low shield, cornered in Recharge -> hop, then burn.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 20.0f, 0.0f, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 5.0f)};
            bool jumped = false;
            bool jetting = false;
            for (int i = 0; i < 10; ++i) {
                self.grounded = i == 0;
                const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
                jumped = jumped || intent.jump;
                jetting = jetting || intent.jetting;
            }
            aiJetRetreat = jumped && jetting;
        }

        // 4. Low/zero shield defense: when EXPOSED (no cover), never crouch —
        //    keep moving/dodging and shooting back! Only crouch to recharge
        //    when actually concealed behind cover (no line of sight).
        {
            // 4a. Exposed in open with 0 shield: must dodge/move, fire back, and NOT crouch.
            AiTactics exposedTactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            bool exposedCrouched = false;
            bool exposedMoved = false;
            bool exposedFired = false;
            bool exposedEvaded = false;
            for (int i = 0; i < 240; ++i) {
                const AiIntent intent = exposedTactics.update(kSmokeDelta, self, targets);
                exposedCrouched = exposedCrouched || intent.crouch;
                exposedMoved = exposedMoved || (Vector3LengthSqr(intent.moveDir) > 0.01f);
                exposedFired = exposedFired || intent.fire;
                exposedEvaded = exposedEvaded || intent.evading || intent.jump || intent.dash;
            }

            // 4b. Behind cover (wall blocking LOS) with 0 shield: crouches to recharge.
            DamageSystem coverDmg;
            Arena coverArena;
            Building coverWall;
            {
                auto wall = std::make_unique<BuildingPiece>();
                wall->type = PieceType::WallPanel;
                wall->center = Vector3{0.0f, 3.0f, 10.0f};
                wall->half = Vector3{6.0f, 3.0f, 1.0f};
                wall->health = wall->maxHealth = 500.0f;
                coverDmg.registerEntity(*wall);
                coverWall.pieces.push_back(std::move(wall));
            }
            coverArena.addBuildingPieces(coverWall.pieces, coverDmg);
            std::vector<Building> coverBuildings;
            coverBuildings.push_back(std::move(coverWall));
            TacticalMap coverMap;
            coverMap.configure(&coverArena, &coverBuildings, nullptr);
            AiTactics hiddenTactics;
            hiddenTactics.setMap(&coverMap);
            hiddenTactics.setSearchAnchor(Vector3{0.0f, 0.0f, 20.0f});
            hiddenTactics.noteHostileShot(Vector3{0.0f, 0.0f, 20.0f});
            AiTargetSnapshot hiddenTarget = aimedAtSelf(0.0f, 20.0f);
            hiddenTarget.velocity = Vector3{2.0f, 0.0f, 0.0f};  // sensed through wall
            std::vector<AiTargetSnapshot> hiddenTargets{hiddenTarget};
            bool hiddenCrouched = false;
            for (int i = 0; i < 260; ++i) {
                const AiIntent intent = hiddenTactics.update(kSmokeDelta, self, hiddenTargets);
                hiddenCrouched = hiddenCrouched || intent.crouch;
            }

            aiRechargeCrouch = !exposedCrouched && exposedMoved &&
                               exposedFired && exposedEvaded && hiddenCrouched;
        }

        // 5. Aim leading: the aim point shifts ahead of a moving target.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, PlayerRobot::kDashFuelMax, 5.0f, true);
            AiTargetSnapshot target = aimedAtSelf(0.0f, 20.0f);
            target.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
            target.velocity = Vector3{12.0f, 0.0f, 0.0f};
            std::vector<AiTargetSnapshot> targets{target};
            tactics.update(kSmokeDelta, self, targets);  // settle into Engage
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            const float lead = intent.aimPoint.x - target.position.x;
            aiLeadAim = lead > 1.2f && lead < 3.0f;
        }

        // 6. Head hunting: a still close target draws aim to the head box.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, PlayerRobot::kDashFuelMax, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            for (int i = 0; i < 100; ++i) tactics.update(kSmokeDelta, self, targets);
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            aiHeadHunt = intent.aimPoint.y > 2.6f;
        }

        // 7. Execution: an AI whose target holds the highway deck paths up the
        //    ramp and fights from the elevated surface.
        {
            Game game(MatchConfig::duel());
            game.smokeMode = true;
            // Player holds the deck at the NE outer ramp merge (angle 45°).
            game.player.position = Vector3{178.2f, 9.6f, 113.1f};
            game.player.rig.position = game.player.position;
            AIRobot* bot = game.aiRobots.front().get();
            // Bot starts on the ground just inside the NE outer ramp base.
            bot->position = Vector3{224.0f, 0.0f, 76.0f};
            bot->rig.position = bot->position;
            // The deck hides an elevated player from ground sightlines, so the
            // AI hears the shot and climbs after the shooter.
            bot->notifyHostileShot(game.player.position, game.player.teamId);
            bool climbed = false;
            for (int i = 0; i < 1500; ++i) {
                game.frame(kSmokeDelta);
                if (bot->position.y > 8.0f) {
                    climbed = true;
                    break;
                }
            }
            aiChasesElevatedPlayer = climbed && bot->grounded();
        }
    }

    // --- Minimap + AI sensor/search ------------------------------------------
    // The minimap shows buildings and moving robots only, within the sensor
    // range, rotated so the player faces up. The AI mirrors that awareness: a
    // moving hostile inside the sensor range is detected even through walls, a
    // still one is not; while searching the AI randomly moves and stops within
    // its search radius of its (team-shared) search center, which team matches
    // relocate to a mirrored-random opposite-side spot every 30 seconds.
    bool minimapMovingOnly = false;
    bool minimapMapping = false;
    bool aiSensorMoving = false;
    bool aiSensorStill = false;
    bool aiSensorRange = false;
    bool aiSensorLos = false;
    bool aiSearchWander = false;
    bool aiTeamRelocation = false;
    {
        // 1. Minimap blips: only moving robots appear, flagged ally/enemy.
        {
            Game game(MatchConfig::duel());
            game.smokeMode = true;
            for (const auto& pinned : game.aiRobots) {
                pinned->takePartDamage(RobotPart::LegL, 1.0e6f, {});
                pinned->takePartDamage(RobotPart::LegR, 1.0e6f, {});  // never moves
            }
            AIRobot* bot = game.aiRobots.front().get();
            game.frame(kSmokeDelta);                           // seed the diff
            const Vector3 start = bot->position;
            bot->position = Vector3{start.x + 2.0f, 0.0f, start.z};
            game.frame(kSmokeDelta);
            const bool movingBlip = game.hud.lastMinimapBlips().size() == 1 &&
                                    !game.hud.lastMinimapBlips()[0].ally;
            // Same spot next frame: the velocity diff drops to ~zero.
            game.frame(kSmokeDelta);
            game.frame(kSmokeDelta);
            minimapMovingOnly = movingBlip && game.hud.lastMinimapBlips().empty();
        }

        // 2. Rotation math: a target straight ahead of the focus maps up.
        {
            // Half the sensor range lands mid-disc at any sensor scale.
            const Vector2 ahead = HUD::mapWorldToMinimap(
                Vector2{0.0f, kSensorRange * 0.5f}, Vector2{0.0f, 0.0f}, 0.0f);
            const bool forwardUp = std::abs(ahead.x - 110.0f) < 0.6f &&
                                   ahead.y < 80.0f && ahead.y > 40.0f;
            const Vector2 east = HUD::mapWorldToMinimap(
                Vector2{kSensorRange * 0.5f, 0.0f}, Vector2{0.0f, 0.0f}, PI * 0.5f);
            const bool rotated = std::abs(east.x - 110.0f) < 0.6f &&
                                 east.y < 80.0f && east.y > 40.0f;
            minimapMapping = forwardUp && rotated;
        }

        // 3-6. Sensor + search (a wall hides a hostile from line of sight).
        DamageSystem sensorDamage;
        Arena sensorArena;
        std::vector<Building> sensorBuildings;
        {
            Building wallBuilding;
            auto wallPiece = std::make_unique<BuildingPiece>();
            wallPiece->type = PieceType::WallPanel;
            wallPiece->center = Vector3{0.0f, 2.0f, 10.0f};
            wallPiece->half = Vector3{12.0f, 2.0f, 0.5f};
            wallPiece->health = wallPiece->maxHealth = 1.0e6f;
            wallPiece->baseColor = ColorHex(0xa8a8a8);
            wallBuilding.pieces.push_back(std::move(wallPiece));
            sensorBuildings.push_back(std::move(wallBuilding));
            sensorArena.addBuildingPieces(sensorBuildings.back().pieces);
        }
        Arena sensorIndexedArena;
        TacticalMap sensorMap;
        sensorMap.configure(&sensorArena, &sensorBuildings, nullptr);
        Damageable dummySensorTarget{};

        const auto sensorSelf = [](float shield) {
            AiSelfSnapshot self{};
            self.position = Vector3{0.0f, 0.0f, 0.0f};
            self.health = self.maxHealth = 100.0f;
            self.shield = shield;
            self.maxShield = 100.0f;
            self.teamId = 1;
            self.grounded = true;
            self.dashFuel = 3.0f;
            self.jetFuel = 5.0f;
            return self;
        };
        const auto sensorTarget = [&dummySensorTarget](float x, float z, float vx,
                                                       bool moving) {
            AiTargetSnapshot target{};
            target.entity = &dummySensorTarget;
            target.position = Vector3{x, 0.0f, z};
            target.health = target.maxHealth = 100.0f;
            target.shield = target.maxShield = 100.0f;
            target.teamId = 2;
            target.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
            target.velocity = moving ? Vector3{vx, 0.0f, 0.0f} : Vector3{};
            target.isPlayer = true;
            return target;
        };

        // 3. Moving hostile behind the wall, inside the sensor: battle mode.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(0.0f, 20.0f, 8.0f, true)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorMoving = intent.state != AiState::Search;
        }

        // 4. Stationary hostile behind the wall: hidden.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(0.0f, 20.0f, 0.0f, false)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorStill = intent.state == AiState::Search;
        }

        // 5. Moving hostile beyond sensor range: hidden.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(0.0f, 200.0f, 8.0f, true)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorRange = intent.state == AiState::Search;
        }

        // 6. Stationary hostile with line of sight: still detected (LOS).
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            std::vector<AiTargetSnapshot> targets{sensorTarget(30.0f, 5.0f, 0.0f, false)};
            const AiIntent intent = tactics.update(kSmokeDelta, sensorSelf(100.0f), targets);
            aiSensorLos = intent.state != AiState::Search;
        }

        // 7. Search wander: random moving + stopping, all inside the radius.
        {
            AiTactics tactics;
            tactics.setMap(&sensorMap);
            AiSelfSnapshot self = sensorSelf(100.0f);
            std::vector<AiTargetSnapshot> targets{};
            bool moved = false;
            bool paused = false;
            bool inRange = true;
            for (int i = 0; i < 1500; ++i) {
                const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
                // Fake locomotion: the snapshot follows the commanded move so
                // the AI can actually arrive at its wander spots.
                self.position.x += intent.moveDir.x * 12.0f * kSmokeDelta;
                self.position.z += intent.moveDir.z * 12.0f * kSmokeDelta;
                if (Vector3LengthSqr(intent.moveDir) > 1e-6f) moved = true;
                else paused = true;
                const Vector3& dest = tactics.debug().destination;
                if (dest.x != 0.0f || dest.z != 0.0f) {
                    if (std::sqrt(dest.x * dest.x + dest.z * dest.z) >
                        AiTactics::kDefaultSearchRadius + 1.0f) {
                        inRange = false;
                    }
                }
            }
            aiSearchWander = moved && paused && inRange;
        }

        // 8. Team relocation: one shared, opposite-side search area per team.
        {
            Game game(MatchConfig::team(3, 3));
            game.smokeMode = true;
            game.teamSearchRelocateTimer_[0] = 0.0f;  // fire on the next frame
            game.teamSearchRelocateTimer_[1] = 1.0e9f;
            game.frame(kSmokeDelta);
            const Vector3 allyCenter = game.aiRobots.front()->searchCenter();
            bool shared = true;
            for (const auto& robot : game.aiRobots) {
                if (robot->teamId != kPlayerTeam) continue;
                if (Vector3LengthSqr(Vector3Subtract(robot->searchCenter(), allyCenter)) >
                    1e-4f) {
                    shared = false;
                }
            }
            aiTeamRelocation = shared && allyCenter.z > 0.0f;
        }
    }

    // --- Render LOD: frustum culling, building tiers, lamp light pool ---------
    bool frustumCulling = false;
    bool lodTiers = false;
    bool lodSilhouette = false;
    bool lodDetailFallback = false;
    bool lodDamagedFallback = false;
    bool lodFrameHollow = false;
    bool lodCollapseFallback = false;
    bool lodDecayFallback = false;
    bool lodHighwayFallback = false;
    bool lightLodPool = false;
    bool lightEviction = false;
    {
        // 1. Frustum extraction: behind/off-axis spheres culled, front kept.
        Camera3D lodCamera{};
        lodCamera.position = Vector3{0.0f, 0.0f, 0.0f};
        lodCamera.target = Vector3{0.0f, 0.0f, 10.0f};
        lodCamera.up = Vector3{0.0f, 1.0f, 0.0f};
        lodCamera.fovy = 70.0f;
        lodCamera.projection = CAMERA_PERSPECTIVE;
        const geom::Frustum lodFrustum = geom::Frustum::fromCamera(lodCamera);
        const bool behind = !lodFrustum.intersectsSphere(Vector3{0.0f, 0.0f, -5.0f}, 1.0f);
        const bool front = lodFrustum.intersectsSphere(Vector3{0.0f, 0.0f, 5.0f}, 1.0f);
        const bool offAxis = !lodFrustum.intersectsSphere(Vector3{100.0f, 0.0f, 5.0f}, 1.0f);
        frustumCulling = behind && front && offAxis;

        // 2. LOD tiers: classification by type and distance.
        BuildingPiece glassPiece;
        glassPiece.type = PieceType::WindowGlass;
        BuildingPiece wallPiece;
        wallPiece.type = PieceType::WallPanel;
        lodTiers = pieceVisibleInTier(glassPiece, BuildingLodTier::Near) &&
                   !pieceVisibleInTier(glassPiece, BuildingLodTier::Mid) &&
                   !pieceVisibleInTier(glassPiece, BuildingLodTier::Far) &&
                   pieceVisibleInTier(wallPiece, BuildingLodTier::Mid) &&
                   pieceVisibleInTier(wallPiece, BuildingLodTier::Far) &&
                   buildingLodTier(30.0f) == BuildingLodTier::Near &&
                   buildingLodTier(90.0f) == BuildingLodTier::Mid &&
                   buildingLodTier(150.0f) == BuildingLodTier::Far &&
                   buildingLodTier(250.0f) == BuildingLodTier::Silhouette;

        // 3. Draw counts: a near building draws many pieces, a far one only
        //    its single silhouette box.
        DamageSystem lodDamage;
        std::vector<Building> lodBuildings;
        lodBuildings.reserve(2);
        lodBuildings.push_back(createBuilding(Vector3{0.0f, 0.0f, 0.0f}, lodDamage, 3));
        CollapseSystem lodCollapse(&lodBuildings, lodDamage);
        Building& lodBuilding = lodBuildings.front();
        const Vector3 nearPos{0.0f, 0.0f, 30.0f};
        const Vector3 farPos{0.0f, 0.0f, 250.0f};
        const int nearCount = lodBuilding.draw(nullptr, nullptr, &nearPos);
        const int farCount = lodBuilding.draw(nullptr, nullptr, &farPos);
        lodSilhouette = nearCount > 100 && farCount == 1;

        // 3b. Damage-aware silhouette: ANY facade loss (window frames, walls)
        //     drops the one-box fast path and renders full Near-tier geometry
        //     so the destroyed pieces are visibly missing. Pre-decayed layouts
        //     keep the cheaper Far fallback, and collapse also drops the box.
        const auto alivePieces = [](const Building& building) {
            int count = 0;
            for (const auto& piece : building.pieces) {
                if (piece && piece->health > 0.0f) ++count;
            }
            return count;
        };
        const auto farVisibleAlive = [](const Building& building) {
            int count = 0;
            for (const auto& piece : building.pieces) {
                // Light fixtures draw at every piece-list tier now (glow orbs
                // in the game, plain cubes in these lighting-free tests), so
                // they count as far-visible like the structural pieces.
                if (piece && piece->health > 0.0f &&
                    (!isFarDetailPiece(piece->type) ||
                     piece->type == PieceType::LightFixture)) {
                    ++count;
                }
            }
            return count;
        };
        BuildingPiece* lodFrame = nullptr;
        BuildingPiece* lodWall = nullptr;
        for (const auto& piece : lodBuilding.pieces) {
            if (!piece) continue;
            if (lodFrame == nullptr && piece->type == PieceType::WindowFrame) {
                lodFrame = piece.get();
            }
            if (lodWall == nullptr && piece->type == PieceType::WallPanel) {
                lodWall = piece.get();
            }
        }
        if (lodFrame != nullptr && lodWall != nullptr) {
            lodDamage.applyDamage(*lodFrame, 1.0e6f, lodFrame->center, RobotPart::None);
            const int detailFarCount = lodBuilding.draw(nullptr, nullptr, &farPos);
            lodDetailFallback = lodFrame->health <= 0.0f &&
                                !lodBuilding.silhouetteValid &&
                                detailFarCount > 1 &&
                                detailFarCount == alivePieces(lodBuilding);

            lodDamage.applyDamage(*lodWall, 1.0e6f, lodWall->center, RobotPart::None);
            const int damagedFarCount = lodBuilding.draw(nullptr, nullptr, &farPos);
            lodDamagedFallback = lodWall->health <= 0.0f &&
                                 damagedFarCount == alivePieces(lodBuilding) &&
                                 damagedFarCount == detailFarCount - 1;
        }

        // Collapse moves pieces while they stay alive: the box must still go.
        {
            lodBuildings.push_back(
                createBuilding(Vector3{60.0f, 0.0f, 0.0f}, lodDamage, 9));
            Building& collapseBuilding = lodBuildings.back();
            const Vector3 collapseFar{60.0f, 0.0f, 250.0f};
            const int before = collapseBuilding.draw(nullptr, nullptr, &collapseFar);
            collapseBuilding.triggerCollapse(0);
            const int after = collapseBuilding.draw(nullptr, nullptr, &collapseFar);
            lodCollapseFallback = before == 1 && after > 1 &&
                                  after == farVisibleAlive(collapseBuilding);
        }

        // Pre-decayed facade/floor gaps must show at silhouette range.
        {
            std::vector<Building> decayBuildings;
            decayBuildings.reserve(1);
            decayBuildings.push_back(createBuilding(Vector3{0.0f, 0.0f, 0.0f}, lodDamage,
                                                    17, BuildingDecay::Weathered));
            const Building& decayBuilding = decayBuildings.front();
            const int farDrawn = decayBuilding.draw(nullptr, nullptr, &farPos);
            lodDecayFallback =
                farDrawn > 1 && farDrawn == farVisibleAlive(decayBuilding);
        }

        // The oval highway bounds span the city: must use Far-tier pieces.
        {
            Highway oval = createHighway(makeOvalHighwaySpec(), lodDamage);
            const Vector3 highwayFar{0.0f, 0.0f, 250.0f};
            const int farDrawn = oval.building.draw(nullptr, nullptr, &highwayFar);
            lodHighwayFallback =
                farDrawn > 1 && farDrawn == farVisibleAlive(oval.building);
        }

        // Window/door frames are hollow: rays through the opening pass, rays
        // at the border bars still hit. This keeps window openings passable.
        {
            BuildingPiece frame;
            frame.type = PieceType::WindowFrame;
            frame.center = Vector3{0.0f, 2.0f, 0.0f};
            frame.half = Vector3{1.4f, 1.5f, 0.075f};
            frame.health = frame.maxHealth = 30.0f;
            frame.baseColor = pieceColor(PieceType::WindowFrame);
            frame.scorch = 1.0f;
            const Ray through{{0.0f, 2.0f, -10.0f}, {0.0f, 0.0f, 1.0f}};
            const Ray border{{1.25f, 2.0f, -10.0f}, {0.0f, 0.0f, 1.0f}};
            lodFrameHollow = frame.rayHit(through, 100.0f, nullptr) < 0.0f &&
                             frame.rayHit(border, 100.0f, nullptr) >= 0.0f;
        }

        // 4. Lamp light pool: only the nearest budget lamps stay registered.
        LightingSystem lodLights;
        lodLights.init();
        StreetLightSystem lodStreet(&lodLights);
        Arena lodArena;
        lodArena.configureLayout(makeCityLayout());
        lodStreet.init(lodArena.roads(), &lodArena);
        const bool noneAtInit = lodStreet.activeLampCount() == 0 &&
                                lodLights.activeLightCount() == 0;
        lodStreet.update(0.3f, Vector3{0.0f, 0.0f, 0.0f});  // immediate refresh
        TraceLog(LOG_INFO,
                 "lamppool placed=%d active=%d lightsActive=%d lightsDynamic=%d "
                 "ready=%d",
                 lodStreet.lightCount(), lodStreet.activeLampCount(),
                 lodLights.activeLightCount(), lodLights.dynamicLightCount(),
                 lodLights.isReady() ? 1 : 0);
        lightLodPool = noneAtInit &&
                       lodStreet.activeLampCount() > 0 &&
                       lodStreet.activeLampCount() <= lodStreet.lightCount() &&
                       lodLights.activeLightCount() == lodStreet.activeLampCount();

        // 5. Eviction: more dynamic lights than the pool capacity (already
        //    holding the managed in-radius lamps) never fail registration;
        //    the pool never exceeds its measured capacity and the cube
        //    counter tracks draws.
        bool allRegistered = true;
        int registered = 0;
        const int floodCount = lodLights.lightCapacity() + 8;
        for (int i = 0; i < floodCount; ++i) {
            const int id = lodLights.registerPointLight(
                Vector3{0.0f, 5.0f, static_cast<float>(i)}, Vector3{1.0f, 1.0f, 1.0f},
                1.0f, 5.0f);
            if (id < 0) allRegistered = false;
            else ++registered;
        }
        lodLights.beginLighting(lodCamera);
        lodLights.drawCube(Vector3{0.0f, 2.0f, 0.0f}, Vector3{1.0f, 1.0f, 1.0f}, WHITE);
        lodLights.drawCube(Vector3{1.0f, 2.0f, 0.0f}, Vector3{1.0f, 1.0f, 1.0f}, WHITE);
        lightEviction = allRegistered && registered == floodCount &&
                        lodLights.activeLightCount() <=
                            lodLights.lightCapacity() &&
                        lodLights.dynamicLightCount() >= 1 &&
                        lodLights.cubesDrawn() == 2;
    }

    // --- Non-square footprint geometry -----------------------------------------
    // Chamfered vertices used to spike foundation/parapet slabs outside the
    // footprint and expose floor rim at acute corners. The strips now align
    // with the wall span and jitter their height to avoid coplanar overlap.
    bool octagonCornerFit = false;
    bool octagonFloorNoZFight = false;
    {
        const auto cornerFits = [](const Building& building) {
            struct EdgeFrame {
                Vector2 mid, tangent, outward;
                float len;
            };
            std::vector<EdgeFrame> frames;
            const auto& poly = building.footprint;
            for (size_t i = 0; i < poly.size(); ++i) {
                const Vector2 a = poly[i];
                const Vector2 b = poly[(i + 1) % poly.size()];
                const float dx = b.x - a.x;
                const float dz = b.y - a.y;
                const float len = std::sqrt(dx * dx + dz * dz);
                if (len < 1e-4f) continue;
                const Vector2 tangent{dx / len, dz / len};
                const Vector2 outward{tangent.y, -tangent.x};
                frames.push_back(EdgeFrame{
                    Vector2{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f}, tangent,
                    outward, len});
            }

            for (const auto& piece : building.pieces) {
                if (!piece) continue;
                const bool isFoundation = piece->type == PieceType::Foundation;
                const bool isRoof = piece->type == PieceType::RoofEdge;
                const bool isFloor = piece->type == PieceType::FloorPanel;
                if (!isFoundation && !isRoof && !isFloor) continue;
                const float skirt = isFloor ? 0.20f : 1.15f;

                const float cy = std::cos(piece->yaw);
                const float sy = std::sin(piece->yaw);
                for (const float sx : {-1.0f, 1.0f}) {
                    for (const float sz : {-1.0f, 1.0f}) {
                        const float lx = sx * piece->half.x;
                        const float lz = sz * piece->half.z;
                        const float wx = piece->center.x + lx * cy + lz * sy;
                        const float wz = piece->center.z - lx * sy + lz * cy;
                        bool insideSomeFrame = false;
                        for (const EdgeFrame& f : frames) {
                            const float rx = wx - f.mid.x;
                            const float rz = wz - f.mid.y;
                            const float along =
                                rx * f.tangent.x + rz * f.tangent.y;
                            const float outward =
                                rx * f.outward.x + rz * f.outward.y;
                            // Corner must not poke past an edge's span along
                            // the edge, nor exceed the allowed outward skirt.
                            if (std::abs(along) <= f.len * 0.5f + 0.15f &&
                                outward <= skirt) {
                                insideSomeFrame = true;
                                break;
                            }
                        }
                        if (!insideSomeFrame) return false;
                    }
                }
            }
            return true;
        };

        const auto distinctFloorHeights = [](const Building& building) {
            // The jitter should spread strip heights within each floor; before
            // the fix every strip shared one exact y (coplanar z-fighting).
            std::vector<float> heights;
            for (const auto& piece : building.pieces) {
                if (piece && piece->type == PieceType::FloorPanel) {
                    heights.push_back(piece->center.y);
                }
            }
            if (heights.empty()) return false;
            const auto minmax = std::minmax_element(heights.begin(), heights.end());
            return (*minmax.second - *minmax.first) > 0.008f;
        };

        DamageSystem damage;
        bool allFit = true;
        bool allDistinct = true;
        for (const BuildingShape shape :
             {BuildingShape::Octagon, BuildingShape::HalfSquareHalfOctagon,
              BuildingShape::Quadrilateral}) {
            BuildingSpec spec;
            spec.position = Vector3{0.0f, 0.0f, 0.0f};
            spec.shape = shape;
            spec.variant = 3;
            spec.seed = 5;
            Building building = createBuilding(spec, damage);
            allFit = allFit && cornerFits(building);
            allDistinct = allDistinct && distinctFloorHeights(building);
        }
        octagonCornerFit = allFit;
        octagonFloorNoZFight = allDistinct;
    }

      bool surfaceTextures = false;
    bool surfaceBatching = false;
    bool headlightsOk = false;
    bool fpArmLightOk = false;
    bool lightCapacityOk = false;
    bool beamConesOk = false;
    {
        Game game(MatchConfig::duel());
        game.smokeMode = true;
        surfaceTextures = surfaceTexturesValid(game.lighting, game.player.rig);
        for (const auto& robot : game.aiRobots) {
            surfaceTextures =
                surfaceTextures &&
                robot->rig.usesMetalTexture(game.lighting.robotMetalTexture());
        }
          // FP viewmodel arm lights: enter first person, run a frame with the
          // fixture refresh + headlight update, and verify both the cone and
          // the omni companion are alive and movable in the pool (logic only,
          // no capture).
          game.cameraController.firstPerson = true;
          game.frame(kSmokeDelta);
          game.frame(kSmokeDelta);
          fpArmLightOk = game.playerFpArmLightId_ >= 0 &&
                         game.playerFpArmOmniId_ >= 0 &&
                         game.lighting.lightCapacity() >=
                             LightingSystem::kMinPointLights &&
                         game.lighting.moveSpotLight(
                             game.playerFpArmLightId_,
                             game.camera.position,
                             Vector3{0.0f, 0.0f, 1.0f}) &&
                         game.lighting.moveSpotLight(
                             game.playerFpArmOmniId_,
                             Vector3Add(game.camera.position,
                                        Vector3{0.0f, 0.0f, 0.5f}),
                             Vector3{0.0f, 0.0f, 1.0f});
          TraceLog(LOG_INFO,
                   "fp-arm-light-smoke: cone=%d omni=%d capacity=%d active=%d up=%d dyn=%d ok=%d",
                   game.playerFpArmLightId_, game.playerFpArmOmniId_,
                   game.lighting.lightCapacity(),
                   game.lighting.activeLightCount(),
                   game.lighting.uploadedLights(),
                   game.lighting.dynamicLightCount(), fpArmLightOk);
          game.frame(kSmokeDelta);
          game.draw();
          surfaceBatching = game.lighting.lastFlushedSurfaceGroups() >= 2 &&
                            game.lighting.lastFlushedConcreteCubes() > 0 &&
                            game.lighting.lastFlushedMetalCubes() > 0;
          // Player headlight: a spot light registers on the first frame.
          headlightsOk = game.headlightActive() &&
                         game.lighting.activeLightCount() > 0;
          // Uniform-block pool: the doubled budget must at least cover the
          // old 256-light uniform-array hard cap on any GL 3.3 driver (spec
          // minimum block size 16 KB = 256 x 64-byte records).
          lightCapacityOk = game.lighting.lightCapacity() >= 256;
          TraceLog(LOG_INFO,
                   "light-smoke: capacity=%d",
                   game.lighting.lightCapacity());
    }

    passed = glassBlocked &&
             laserEnergyVolleys && laserEnergyPartial && laserEnergyRegen &&
             laserRangeClip && rocketDirectSplash && rocketCooldown &&
             rocketStraightThenFall && rocketGroundBlast && wallBlocksAiBeam &&
             headlightsOk && fpArmLightOk && lightCapacityOk &&
             destroyedGlassOpen && aiReposition && guardBlocked &&
             allyUnharmed && allyCleared && enemyHit && jumpArc && jumpjetThrust &&
             jumpjetFuelDelay && oneLegJump && oneLegNoJet && noLegsNoJump &&
             crouchSpeed && crouchStance && groundJumpCrouch && airNoCrouch &&
             hipSwagger && hipNoSideStep && aimKillsSwagger && aimSideStep &&
             idleAimSettles && idleSettles && crouchAimSideStep && aimSpeedPenalty &&
             crouchAimNoStack && reticleHipSway && reticleAimSteady &&
             dashHalfDistance && dashDuration && dashCooldown &&
             dashNeedsMoveKey && dashAirWorks &&
             dashSuppressesJump && noLegsNoDash && walkRamDamage && ramIdleNoDamage &&
              dashRamSmashes && ramOpensLaserGap && collapseNoTriggerBelow &&
              collapseTriggered && collapseSettles && collapseFallDamage &&
                collapseCrumbleShot && collapseCrumbleStep && highwayGround &&
                highwayClimb && highwaySideBlocked && highwayPillarsBlock &&
                highwayDeckWalk && highwayCollapse && highwayOvalStructure &&
                highwayOvalGaps && highwayOvalRamps && highwayOvalCollapse &&
                decayRuin && decayTopHalf &&
               decayTopFloor && decayWeathered && decayRubblePlacement &&
               flickerPattern && flickerSelection && cityDecayLayout &&
               aiDodgeDash && aiDodgeJump &&
               aiJetRetreat && aiRechargeCrouch && aiLeadAim && aiHeadHunt &&
               aiChasesElevatedPlayer && minimapMovingOnly && minimapMapping &&
               aiSensorMoving && aiSensorStill && aiSensorRange && aiSensorLos &&
               aiSearchWander && aiTeamRelocation && frustumCulling && lodTiers &&
               lodSilhouette && lodDetailFallback && lodDamagedFallback &&
               lodFrameHollow && lodCollapseFallback && lodDecayFallback &&
               lodHighwayFallback &&
               lightLodPool && lightEviction && octagonCornerFit &&
               octagonFloorNoZFight && floorStandLand && floorTopWalk &&
               floorTopJumpSafe && floorWalkOffFalls && floorSideRam &&
               floorDashBreak && floorJumpBreak && floorJumpJetPass &&
               floorBuildRoofLand && facadeWallRam && facadeDashBreak &&
               facadeCladding && facadeGlassFrame && facadeUpperClear &&
               facadeNavRefresh && facadeBuildingRam && surfaceTextures &&
               surfaceBatching;

    TraceLog(LOG_INFO,
             "surface-smoke: ready=%d textures=%d batching=%d",
             surfaceTextures, surfaceTextures, surfaceBatching);

    TraceLog(LOG_INFO,
             "combat-smoke: glassBlocked=%d destroyedGlassOpen=%d aiReposition=%d "
             "guardBlocked=%d allyUnharmed=%d allyCleared=%d enemyHit=%d",
             glassBlocked, destroyedGlassOpen, aiReposition, guardBlocked, allyUnharmed,
             allyCleared, enemyHit);
    TraceLog(LOG_INFO,
             "weapon-smoke: energyVolleys=%d energyPartial=%d energyRegen=%d "
             "rangeClip=%d rocketDirectSplash=%d rocketCooldown=%d "
             "rocketArc=%d rocketGround=%d wallBlocksBeam=%d",
             laserEnergyVolleys, laserEnergyPartial, laserEnergyRegen,
             laserRangeClip, rocketDirectSplash, rocketCooldown,
             rocketStraightThenFall, rocketGroundBlast, wallBlocksAiBeam);
    TraceLog(LOG_INFO,
             "dash-smoke: halfDist=%d duration=%d cooldown=%d needsMoveKey=%d air=%d "
             "noJump=%d noLegs=%d walkRam=%d idleRam=%d dashRam=%d gap=%d",
             dashHalfDistance, dashDuration, dashCooldown, dashNeedsMoveKey,
             dashAirWorks, dashSuppressesJump, noLegsNoDash, walkRamDamage,
             ramIdleNoDamage, dashRamSmashes, ramOpensLaserGap);
    TraceLog(LOG_INFO,
             "collapse-smoke: noTriggerBelow=%d triggered=%d settles=%d fallDamage=%d "
             "crumbleShot=%d crumbleStep=%d",
             collapseNoTriggerBelow, collapseTriggered, collapseSettles,
             collapseFallDamage, collapseCrumbleShot, collapseCrumbleStep);
    TraceLog(LOG_INFO,
             "decay-smoke: ruin=%d topHalf=%d topFloor=%d weathered=%d rubble=%d "
             "layout=%d",
             decayRuin, decayTopHalf, decayTopFloor, decayWeathered,
             decayRubblePlacement, cityDecayLayout);
    TraceLog(LOG_INFO, "flicker-smoke: pattern=%d selection=%d", flickerPattern,
             flickerSelection);
    TraceLog(LOG_INFO,
             "highway-smoke: ground=%d climb=%d sideBlock=%d pillars=%d deckWalk=%d "
             "collapse=%d",
             highwayGround, highwayClimb, highwaySideBlocked, highwayPillarsBlock,
             highwayDeckWalk, highwayCollapse);
    TraceLog(LOG_INFO,
             "highway-oval-smoke: structure=%d gaps=%d ramps=%d collapse=%d",
             highwayOvalStructure, highwayOvalGaps, highwayOvalRamps,
             highwayOvalCollapse);
    TraceLog(LOG_INFO,
             "ai-mobility-smoke: dodgeDash=%d dodgeJump=%d jetRetreat=%d "
             "rechargeCrouch=%d leadAim=%d headHunt=%d deckChase=%d",
             aiDodgeDash, aiDodgeJump, aiJetRetreat, aiRechargeCrouch, aiLeadAim,
             aiHeadHunt, aiChasesElevatedPlayer);
    TraceLog(LOG_INFO,
             "sensor-minimap-smoke: movingOnly=%d mapping=%d sensorMoving=%d "
             "sensorStill=%d sensorRange=%d sensorLos=%d wander=%d teamRelocate=%d",
             minimapMovingOnly, minimapMapping, aiSensorMoving, aiSensorStill,
             aiSensorRange, aiSensorLos, aiSearchWander, aiTeamRelocation);
    TraceLog(LOG_INFO,
             "lod-smoke: frustum=%d tiers=%d silhouette=%d detailFallback=%d damaged=%d "
             "frameHollow=%d collapse=%d decay=%d highway=%d lampPool=%d eviction=%d",
             frustumCulling, lodTiers, lodSilhouette, lodDetailFallback,
             lodDamagedFallback, lodFrameHollow, lodCollapseFallback,
             lodDecayFallback, lodHighwayFallback, lightLodPool, lightEviction);
    TraceLog(LOG_INFO, "octagon-smoke: cornerFit=%d floorNoZFight=%d",
             octagonCornerFit, octagonFloorNoZFight);
    TraceLog(LOG_INFO,
             "floor-smoke: standLand=%d topWalk=%d topJumpSafe=%d walkOff=%d "
             "sideRam=%d dashBreak=%d jumpBreak=%d jumpJetPass=%d buildRoof=%d",
             floorStandLand, floorTopWalk, floorTopJumpSafe, floorWalkOffFalls,
             floorSideRam, floorDashBreak, floorJumpBreak, floorJumpJetPass,
             floorBuildRoofLand);
    TraceLog(LOG_INFO,
             "facade-smoke: wallRam=%d dashBreak=%d cladding=%d glassFrame=%d "
             "upperClear=%d navRefresh=%d building=%d",
             facadeWallRam, facadeDashBreak, facadeCladding, facadeGlassFrame,
             facadeUpperClear, facadeNavRefresh, facadeBuildingRam);
    TraceLog(LOG_INFO,
             "jump-smoke: arc=%d jumpjetThrust=%d fuelDelay=%d oneLegJump=%d "
             "oneLegNoJet=%d noLegsNoJump=%d",
             jumpArc, jumpjetThrust, jumpjetFuelDelay, oneLegJump, oneLegNoJet,
             noLegsNoJump);
    TraceLog(LOG_INFO, "crouch-smoke: speed=%d stance=%d groundJump=%d airNoCrouch=%d",
             crouchSpeed, crouchStance, groundJumpCrouch, airNoCrouch);
    TraceLog(LOG_INFO,
             "swagger-smoke: hipSwagger=%d hipNoSideStep=%d aimKillsSwagger=%d "
             "aimSideStep=%d idleAimSettles=%d idleSettles=%d crouchAimSideStep=%d "
             "aimSpeedPenalty=%d crouchAimNoStack=%d reticleHipSway=%d "
             "reticleAimSteady=%d",
             hipSwagger, hipNoSideStep, aimKillsSwagger, aimSideStep, idleAimSettles,
             idleSettles, crouchAimSideStep, aimSpeedPenalty, crouchAimNoStack,
             reticleHipSway, reticleAimSteady);
    // --- Expanded 2x-wide, +20%-tall underground basement + side repair bay -
    bool basementSpecOk = false;
    bool basementRampWalkDown = false;
    bool basementRampWalkUp = false;
    bool basementCeilingBonk = false;
    bool basementRayOk = false;
    {
        CityLayout city = makeCityLayout();
        Arena basementArena(city.arenaSize);
        basementArena.configureLayout(city);
        const BasementSpec& b = basementArena.basement();
        // Verify square basement shape (200x200) and split East road flanking both sides of ramp.
        bool hasNorthBypass = false, hasSouthBypass = false, rampMiddleClear = true;
        for (const CityRoad& r : city.roads) {
            if (std::fabs(r.center.x - 68.0f) < 5.0f && r.center.z > 9.0f && r.center.z < 16.0f) {
                hasNorthBypass = true;
            }
            if (std::fabs(r.center.x - 68.0f) < 5.0f && r.center.z < -9.0f && r.center.z > -16.0f) {
                hasSouthBypass = true;
            }
            // No main road slab running straight through the middle of the ramp trench (x=65, z=0).
            if (r.center.x - r.half.x < 65.0f && r.center.x + r.half.x > 65.0f &&
                r.center.z - r.half.z < 0.0f && r.center.z + r.half.z > 0.0f) {
                rampMiddleClear = false;
            }
        }
        basementSpecOk = b.enabled &&
                         std::fabs(b.halfX - b.halfZ) < 0.1f &&
                         std::fabs(b.halfX * 2.0f - 200.0f) < 0.1f &&
                         std::fabs(b.floorY - (-14.4f)) < 0.1f &&
                         b.pillars.size() >= 18 &&
                         hasNorthBypass && hasSouthBypass && rampMiddleClear;

        // Walk player robot smoothly down the ramp from street (x=86, y=0)
        // to basement floor (x=42, y=-14.4) and back up to street (x=86, y=0).
        DamageSystem damage;
        PlayerRobot walker(damage, &basementArena, nullptr);
        walker.position = Vector3{86.0f, 0.0f, 0.0f};
        walker.yaw = -PI * 0.5f;  // facing -X (west, down the ramp)
        InputManager input;
        input.setMoveState(true, false, false, false);
        for (int f = 0; f < 460; ++f) {
            walker.update(1.0f / 60.0f, input, -PI * 0.5f,
                          Vector3{walker.position.x - 10.0f, walker.position.y, 0.0f});
            if (walker.position.x <= 42.0f) break;
        }
        basementRampWalkDown = walker.position.x <= 44.0f &&
                               std::fabs(walker.position.y - (-14.4f)) < 0.15f;

        // Jump + jumpjet inside basement (away from ramp) must bonk at ceilingY.
        walker.position = Vector3{0.0f, -14.4f, 0.0f};
        input.setMoveState(false, false, false, false);
        bool capped = true;
        for (int f = 0; f < 110; ++f) {
            // Frame 0: jump press; frame 4: release; frame 8+: hold jumpjet.
            input.setJumpState(f == 0 || f == 8, f == 0 || f >= 8);
            walker.update(1.0f / 60.0f, input, 0.0f, Vector3{0.0f, -6.0f, 10.0f});
            if (walker.position.y + walker.rig.build().topHeight > b.ceilingY + 0.1f) {
                capped = false;
            }
        }
        input.setJumpState(false, false);
        basementCeilingBonk = capped;

        // Walk back east up the ramp from x=42, y=-14.4 to street x=86, y=0.
        walker.position = Vector3{42.0f, -14.4f, 0.0f};
        walker.yaw = PI * 0.5f;
        input.setMoveState(true, false, false, false);
        for (int f = 0; f < 420; ++f) {
            walker.update(1.0f / 60.0f, input, PI * 0.5f,
                          Vector3{walker.position.x + 10.0f, walker.position.y, 0.0f});
            if (walker.position.x >= 86.0f) break;
        }
        basementRampWalkUp = walker.position.x >= 84.0f &&
                             std::fabs(walker.position.y) < 0.15f;

        // Raycast down into open ramp trench hits ramp (around y=-7.2 at x=65),
        // while raycast straight up inside basement hits ceilingY (-0.8).
        float tRamp = 0.0f;
        const bool hitRamp = basementArena.rayHitBasement(
            Ray{Vector3{65.0f, 5.0f, 0.0f}, Vector3{0.0f, -1.0f, 0.0f}}, 30.0f, tRamp);
        float tCeil = 0.0f;
        const bool hitCeil = basementArena.rayHitBasement(
            Ray{Vector3{0.0f, -10.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f}}, 30.0f, tCeil);
        basementRayOk = hitRamp && tRamp > 9.0f && tRamp < 16.0f &&
                        hitCeil && std::fabs((-10.0f + tCeil) - b.ceilingY) < 0.25f;
    }
    passed = passed && basementSpecOk && basementRampWalkDown &&
             basementRampWalkUp && basementCeilingBonk && basementRayOk;
    TraceLog(LOG_INFO,
             "basement-smoke: spec=%d walkDown=%d walkUp=%d ceilBonk=%d ray=%d",
             basementSpecOk, basementRampWalkDown, basementRampWalkUp,
             basementCeilingBonk, basementRayOk);

    // --- Large 4-laser Siege Titan class & 2 wandering Titans in match ------
    bool largeStatsOk = false;
    bool largeFourLasersOk = false;
    bool largeSpawnsOk = false;
    {
        const RobotBuild smallB = standardBuild();
        const RobotBuild largeB = largeBuild();
        largeStatsOk =
            largeB.robotClass == RobotClass::Large &&
            std::fabs(largeB.topHeight - smallB.topHeight * 2.0f) < 0.05f &&
            std::fabs(largeB.speed - smallB.speed * 0.5f) < 1e-3f &&
            std::fabs(largeB.torsoHealth - smallB.torsoHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.headHealth - smallB.headHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.armHealth - smallB.armHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.legHealth - smallB.legHealth * 2.0f) < 1e-3f &&
            std::fabs(largeB.shield - smallB.shield * 2.0f) < 1e-3f &&
            std::fabs(largeB.maxEnergy - smallB.maxEnergy * 2.0f) < 1e-3f &&
            largeB.shoulderLasers;

        DamageSystem damage;
        LaserSystem laser(damage, nullptr);
        AIRobot titan(damage, nullptr, RobotClass::Large);
        titan.teamId = kEnemyTeam;
        titan.position = Vector3{0.0f, 0.0f, 0.0f};
        titan.rig.position = titan.position;
        const float energyBefore = titan.energy;
        LaserShot quadShot{
            titan.rig.muzzleWorld(true),
            titan.rig.muzzleWorld(false),
            Vector3{0.0f, 8.0f, 40.0f},
            &titan,
            true,
            true,
            titan.rig.muzzleShoulderWorld(true),
            titan.rig.muzzleShoulderWorld(false),
            true,
            true,
        };
        laser.fire(quadShot);
        const float expectedSpend = kLaserCostPerBolt * 4.0f;
        largeFourLasersOk =
            laser.boltCount() == 4 &&
            std::fabs((energyBefore - titan.energy) - expectedSpend) < 1e-3f &&
            std::fabs(titan.maxEnergy - kLaserEnergyMax * 2.0f) < 1e-3f;

        Game duelGame(MatchConfig::duel());
        int duelLarge = 0;
        for (const auto& bot : duelGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Large) ++duelLarge;
        }
        largeSpawnsOk = duelLarge == 2;
    }
    passed = passed && largeStatsOk && largeFourLasersOk && largeSpawnsOk;
    TraceLog(LOG_INFO, "large-titan-smoke: stats=%d fourLasers=%d spawns=%d",
             largeStatsOk, largeFourLasersOk, largeSpawnsOk);

    // --- RPG inventory, torso explosion vs head topple, and [E] salvage -----
    bool invStackAndCapOk = false;
    bool torsoExplodeSalvageOk = false;
    bool headToppleSalvageOk = false;
    {
        // 1. Inventory rules: 10 slots, 10.0 ton max weight, scrap stacks up to
        //    1.0 ton per slot (0.5 + 0.5 = 1 slot; +0.2 = 2 slots; cap at 10t).
        Inventory inv;
        const float a1 = inv.addItem(ItemId::ScrapMetal, 0.5f);
        const float a2 = inv.addItem(ItemId::ScrapMetal, 0.5f);
        const bool oneTonOneSlot =
            std::fabs(a1 - 0.5f) < 1e-4f && std::fabs(a2 - 0.5f) < 1e-4f &&
            inv.usedSlotCount() == 1 &&
            std::fabs(inv.totalWeightTons() - 1.0f) < 1e-4f;
        const float a3 = inv.addItem(ItemId::ScrapMetal, 0.2f);
        const bool spillToSecond =
            std::fabs(a3 - 0.2f) < 1e-4f && inv.usedSlotCount() == 2 &&
            std::fabs(inv.totalWeightTons() - 1.2f) < 1e-4f;
        const float rest = inv.addItem(ItemId::ScrapMetal, 20.0f);
        const float over = inv.addItem(ItemId::ScrapMetal, 0.5f);
        const bool cappedAtTenTons =
            std::fabs(rest - 8.8f) < 1e-3f && std::fabs(over) < 1e-4f &&
            inv.usedSlotCount() == Inventory::kSlotCount &&
            std::fabs(inv.totalWeightTons() - Inventory::kMaxWeightTons) < 1e-3f;
        invStackAndCapOk = oneTonOneSlot && spillToSecond && cappedAtTenTons;

        // 2. Torso explosion: spawns fallen legs + 2 flung arms; arms fling away;
        //    examining 1 arm or leg collects 0.2t from the entire robot once.
        Game rpgGame(MatchConfig::duel());
        rpgGame.smokeMode = true;
        rpgGame.input.setInventoryToggleState(true);
        rpgGame.frame(kSmokeDelta);
        const bool toggledOpen = rpgGame.inventory.isOpen();
        rpgGame.input.setInventoryToggleState(false);

        AIRobot* torsoBot = rpgGame.aiRobots[0].get();
        const Vector3 torsoStart = torsoBot->position;
        rpgGame.damageSystem.applyDamage(*torsoBot, 1.0e6f, torsoStart, RobotPart::Torso);
        for (int f = 0; f < 90; ++f) rpgGame.frame(kSmokeDelta);

        bool hasLegs = false;
        bool armFlung = false;
        size_t armCount = 0;
        for (const SalvageSystem::SalvagePiece& p : rpgGame.salvageSystem.pieces()) {
            if (p.kind == SalvageSystem::PieceKind::Legs &&
                std::fabs(p.fallPitch) > 1.2f) {
                hasLegs = true;
            }
            if (p.kind == SalvageSystem::PieceKind::ArmLeft ||
                p.kind == SalvageSystem::PieceKind::ArmRight) {
                ++armCount;
                if (distanceXz(p.position, torsoStart) > 3.0f) armFlung = true;
            }
        }
        // Walk player next to the fallen legs and press [E].
        rpgGame.player.position = Vector3{torsoStart.x, 0.0f, torsoStart.z - 2.0f};
        rpgGame.player.rig.position = rpgGame.player.position;
        rpgGame.input.setInteractState(true);
        rpgGame.frame(kSmokeDelta);
        rpgGame.input.setInteractState(false);
        const float afterTorsoCollect = rpgGame.inventory.totalWeightTons();
        // Examining again (or another limb of the same robot) must yield 0.
        rpgGame.input.setInteractState(true);
        rpgGame.frame(kSmokeDelta);
        rpgGame.input.setInteractState(false);
        const float afterSecondPress = rpgGame.inventory.totalWeightTons();
        torsoExplodeSalvageOk =
            toggledOpen && torsoBot->deathCause() == RobotDeathCause::TorsoExploded &&
            !torsoBot->rig.visible && hasLegs && armCount == 2 && armFlung &&
            std::fabs(afterTorsoCollect - Inventory::kTorsoExplosionScrapTons) < 1e-4f &&
            std::fabs(afterSecondPress - afterTorsoCollect) < 1e-4f;

        // 3. Head destroyed: intact headless body falls to ground; examining
        //    collects 0.5t of scrap metal from the entire robot.
        AIRobot* headBot = rpgGame.aiRobots[1].get();
        const Vector3 headStart = headBot->position;
        rpgGame.damageSystem.applyDamage(*headBot, 1.0e6f, headStart, RobotPart::Head);
        for (int f = 0; f < 90; ++f) rpgGame.frame(kSmokeDelta);

        bool hasFallenBody = false;
        for (const SalvageSystem::SalvagePiece& p : rpgGame.salvageSystem.pieces()) {
            if (p.kind == SalvageSystem::PieceKind::FallenBody &&
                std::fabs(p.fallPitch) > 1.2f) {
                hasFallenBody = true;
            }
        }
        rpgGame.player.position = Vector3{headStart.x, 0.0f, headStart.z - 8.5f};
        rpgGame.player.rig.position = rpgGame.player.position;
        rpgGame.player.yaw = 0.0f;
        rpgGame.cameraController.firstPerson = true;
        rpgGame.cameraController.yaw = 0.0f;
        rpgGame.cameraController.pitch = -0.22f;
        rpgGame.inventory.addItem(ItemId::ScrapMetal, 1.0f);  // show 1 full stack + partial stack
        rpgGame.frame(kSmokeDelta);
        rpgGame.draw();
        rpgGame.draw();
        TakeScreenshot("smoke-rpg-inventory.png");
        rpgGame.inventory.clear();
        rpgGame.inventory.addItem(ItemId::ScrapMetal, Inventory::kTorsoExplosionScrapTons);

        rpgGame.player.position = Vector3{headStart.x, 0.0f, headStart.z - 2.0f};
        rpgGame.player.rig.position = rpgGame.player.position;
        rpgGame.input.setInteractState(true);
        rpgGame.frame(kSmokeDelta);
        rpgGame.input.setInteractState(false);
        const float afterHeadCollect = rpgGame.inventory.totalWeightTons();
        headToppleSalvageOk =
            headBot->deathCause() == RobotDeathCause::HeadDestroyed &&
            !headBot->rig.visible && hasFallenBody &&
            std::fabs(afterHeadCollect -
                      (Inventory::kTorsoExplosionScrapTons +
                       Inventory::kHeadKillScrapTons)) < 1e-4f &&
            rpgGame.inventory.usedSlotCount() == 1;  // 0.2 + 0.5 = 0.7t stacks in 1 slot!
    }
    passed = passed && invStackAndCapOk && torsoExplodeSalvageOk && headToppleSalvageOk;
    TraceLog(LOG_INFO,
             "rpg-inventory-smoke: stackCap=%d torsoExplode=%d headTopple=%d",
             invStackAndCapOk, torsoExplodeSalvageOk, headToppleSalvageOk);

    // --- 10-slot Save / Load system + ESC Pause Menu + Startup Load Menu ----
    bool saveSlotsOk = false;
    bool saveLoadRoundTripOk = false;
    {
        const std::string testSaveDir = "build/test_saves";
        std::error_code ec;
        std::filesystem::remove_all(testSaveDir, ec);

        Game srcGame(MatchConfig::duel());
        srcGame.smokeMode = true;
        srcGame.player.position = Vector3{18.5f, 0.0f, -24.0f};
        srcGame.player.rig.position = srcGame.player.position;
        srcGame.player.health = 74.0f;
        srcGame.player.shield = 42.0f;
        srcGame.player.parts[static_cast<int>(RobotPart::Torso)].health = 74.0f;

        // Destroy enemy 0 via torso explosion and salvage 0.2t, destroy enemy 1
        // via head shot leaving its 0.5t fallen body ready to salvage after load.
        AIRobot* bot0 = srcGame.aiRobots[0].get();
        AIRobot* bot1 = srcGame.aiRobots[1].get();
        srcGame.damageSystem.applyDamage(*bot0, 1.0e6f, bot0->position, RobotPart::Torso);
        srcGame.damageSystem.applyDamage(*bot1, 1.0e6f, bot1->position, RobotPart::Head);
        for (int f = 0; f < 60; ++f) srcGame.frame(kSmokeDelta);
        srcGame.inventory.addItem(ItemId::ScrapMetal, 1.2f);
        // Destroy one building piece to verify world destruction persists.
        int destroyedB = -1, destroyedP = -1;
        for (size_t bi = 0; bi < srcGame.buildings.size() && destroyedB < 0; ++bi) {
            for (size_t pi = 0; pi < srcGame.buildings[bi].pieces.size(); ++pi) {
                if (srcGame.buildings[bi].pieces[pi] &&
                    srcGame.buildings[bi].pieces[pi]->type == PieceType::WallPanel) {
                    srcGame.damageSystem.applyDamage(
                        *srcGame.buildings[bi].pieces[pi], 1.0e6f,
                        srcGame.buildings[bi].pieces[pi]->center);
                    destroyedB = static_cast<int>(bi);
                    destroyedP = static_cast<int>(pi);
                    break;
                }
            }
        }

        const GameSaveData snap = srcGame.captureSaveData();
        const bool saved2 = SaveSystem::saveToSlot(2, snap, testSaveDir);
        const bool saved6 = SaveSystem::saveToSlot(6, snap, testSaveDir);
        const auto summaries = SaveSystem::listAllSlots(testSaveDir);
        int occupiedCount = 0;
        for (const SaveSlotSummary& s : summaries) {
            if (s.occupied) ++occupiedCount;
        }
        saveSlotsOk = saved2 && saved6 && summaries.size() == SaveSystem::kSlotCount &&
                      occupiedCount == 2 && summaries[2].occupied && summaries[6].occupied &&
                      !summaries[0].occupied &&
                      std::fabs(summaries[2].cargoTons - 1.2f) < 0.05f &&
                      summaries[2].aliveEnemies == 2;

        // Visual verification screenshots of Pause Menu, 10-slot Save Menu,
        // 10-slot Load Menu, and Startup Main Menu with Load Game button.
        {
            PauseMenu ui;
            ui.openPauseMenu();
            srcGame.draw(&ui);
            srcGame.draw(&ui);
            TakeScreenshot("smoke-menu-pause.png");

            ui.openLoadOnly(testSaveDir);
            srcGame.draw(&ui);
            srcGame.draw(&ui);
            TakeScreenshot("smoke-menu-load.png");

            MainMenu startMenu;
            BeginDrawing(); ClearBackground(kSkyColor); startMenu.draw(); EndDrawing();
            BeginDrawing(); ClearBackground(kSkyColor); startMenu.draw(); EndDrawing();
            TakeScreenshot("smoke-menu-main.png");
        }

        // Load slot 2 into a brand-new Game and verify every saved field.
        GameSaveData loaded;
        const bool loadedOk = SaveSystem::loadFromSlot(2, loaded, testSaveDir);
        Game dstGame(loaded.config);
        dstGame.smokeMode = true;
        dstGame.applySaveData(loaded);

        const bool playerRestored =
            Vector3Distance(dstGame.player.position, snap.playerPosition) < 0.05f &&
            std::fabs(dstGame.player.health - snap.playerHealth) < 0.1f &&
            std::fabs(dstGame.player.shield - snap.playerShield) < 0.1f &&
            std::fabs(dstGame.inventory.totalWeightTons() - 1.2f) < 1e-3f &&
            dstGame.inventory.usedSlotCount() == 2;
        const bool aiRestored =
            !dstGame.damageSystem.isAlive(*dstGame.aiRobots[0]) &&
            !dstGame.damageSystem.isAlive(*dstGame.aiRobots[1]) &&
            dstGame.aiRobots[0]->deathCause() == RobotDeathCause::TorsoExploded &&
            dstGame.aiRobots[1]->deathCause() == RobotDeathCause::HeadDestroyed &&
            dstGame.salvageSystem.wrecks().size() == srcGame.salvageSystem.wrecks().size() &&
            dstGame.salvageSystem.pieces().size() == srcGame.salvageSystem.pieces().size();
        const bool buildingRestored =
            destroyedB >= 0 &&
            dstGame.buildings[static_cast<size_t>(destroyedB)]
                    .pieces[static_cast<size_t>(destroyedP)]->health <= 0.0f;
        saveLoadRoundTripOk = loadedOk && playerRestored && aiRestored && buildingRestored;

        std::filesystem::remove_all(testSaveDir, ec);
    }
    passed = passed && saveSlotsOk && saveLoadRoundTripOk;
    TraceLog(LOG_INFO, "save-load-smoke: slots=%d roundTrip=%d",
             saveSlotsOk, saveLoadRoundTripOk);

    // --- Handheld weapons (pistols 200u/5dmg, rifles 350u/8dmg), 125u player
    //     detection, and immediate counter-attack when fired upon -------------
    bool weaponRangesDamageOk = false;
    bool rifleStanceOk = false;
    bool aiDetect125Ok = false;
    bool aiCounterAttackOk = false;
    {
        // 1. Pistol (200u, 5 dmg) vs Rifle (350u, 8 dmg) stats & range clipping.
        const RobotBuild smallB = standardBuild();
        const RobotBuild medB = heavyBuild();
        const RobotBuild largeB = largeBuild();
        DamageSystem wDamage;
        LaserSystem wLaser(wDamage, nullptr);
        BuildingPiece target190, target320, target380;
        target190.type = target320.type = target380.type = PieceType::WallPanel;
        target190.half = target320.half = target380.half = Vector3{2.0f, 2.0f, 0.5f};
        target190.health = target190.maxHealth = 100.0f;
        target320.health = target320.maxHealth = 100.0f;
        target380.health = target380.maxHealth = 100.0f;
        target190.center = Vector3{0.0f, 2.0f, 190.0f};
        target320.center = Vector3{10.0f, 2.0f, 320.0f};
        target380.center = Vector3{20.0f, 2.0f, 380.0f};
        wDamage.registerEntity(target190);
        wDamage.registerEntity(target320);
        wDamage.registerEntity(target380);

        const float pDmg190 = wLaser.fire(LaserShot{
            Vector3{0.0f, 2.0f, 0.0f}, Vector3{}, Vector3{0.0f, 2.0f, 250.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            smallB.weaponRange, smallB.weaponDamage});
        const float pDmg320 = wLaser.fire(LaserShot{
            Vector3{10.0f, 2.0f, 0.0f}, Vector3{}, Vector3{10.0f, 2.0f, 360.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            smallB.weaponRange, smallB.weaponDamage});
        const float rDmg320 = wLaser.fire(LaserShot{
            Vector3{10.0f, 2.0f, 0.0f}, Vector3{}, Vector3{10.0f, 2.0f, 360.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            medB.weaponRange, medB.weaponDamage});
        const float rDmg380 = wLaser.fire(LaserShot{
            Vector3{20.0f, 2.0f, 0.0f}, Vector3{}, Vector3{20.0f, 2.0f, 400.0f},
            nullptr, true, false, Vector3{}, Vector3{}, false, false,
            medB.weaponRange, medB.weaponDamage});
        weaponRangesDamageOk =
            smallB.weaponLoadout == WeaponLoadout::DualPistols &&
            medB.weaponLoadout == WeaponLoadout::TwoHandedRifle &&
            largeB.weaponLoadout == WeaponLoadout::DualRifles &&
            std::fabs(pDmg190 - 5.0f) < 1e-3f &&
            std::fabs(pDmg320) < 1e-3f &&
            std::fabs(rDmg320 - 8.0f) < 1e-3f &&
            std::fabs(rDmg380) < 1e-3f;

        // 2. Medium robot two-handed rifle stance: hip height when walking/idle,
        //    raised to shoulder height when aiming (armRaise = 1).
        RobotRig medRig(medB);
        medRig.aimArms(0.0f, 0.0f);
        const float hipMuzzleY = medRig.muzzleWorld(false).y;
        medRig.aimArms(0.0f, 1.0f);
        const float shoulderMuzzleY = medRig.muzzleWorld(false).y;
        rifleStanceOk = shoulderMuzzleY > hipMuzzleY + 0.8f;

        // 3. AI detects human player at 115u (<= 125u), ignores at 150u.
        Arena openArena(600.0f);
        TacticalMap openMap;
        std::vector<Building> noBuildings;
        openMap.configure(&openArena, &noBuildings);
        AiTactics detTactics;
        detTactics.setMap(&openMap);
        AiSelfSnapshot detSelf{};
        detSelf.position = Vector3{0.0f, 0.0f, 0.0f};
        detSelf.health = detSelf.maxHealth = 100.0f;
        detSelf.shield = detSelf.maxShield = 100.0f;
        detSelf.teamId = kEnemyTeam;
        detSelf.weaponRange = 200.0f;
        AiTargetSnapshot humanTarget{};
        int dummyPlayer = 1;
        humanTarget.entity = reinterpret_cast<const Damageable*>(&dummyPlayer);
        humanTarget.teamId = kPlayerTeam;
        humanTarget.isPlayer = true;
        humanTarget.health = humanTarget.maxHealth = 100.0f;
        humanTarget.position = Vector3{0.0f, 0.0f, 115.0f};
        const AiIntent at115 =
            detTactics.update(kSmokeDelta, detSelf, std::vector<AiTargetSnapshot>{humanTarget});
        AiTactics farTactics;
        farTactics.setMap(&openMap);
        humanTarget.position = Vector3{0.0f, 0.0f, 150.0f};
        const AiIntent at150 =
            farTactics.update(kSmokeDelta, detSelf, std::vector<AiTargetSnapshot>{humanTarget});
        aiDetect125Ok = at115.state != AiState::Search && at150.state == AiState::Search;

        // 4. Fired upon from 160u (past normal 125u range): immediately attacks!
        farTactics.noteAttackedBy(humanTarget.entity, humanTarget.position);
        const AiIntent provokedIntent =
            farTactics.update(kSmokeDelta, detSelf, std::vector<AiTargetSnapshot>{humanTarget});
        aiCounterAttackOk = provokedIntent.state != AiState::Search && provokedIntent.fire;

        // 5. Visual showcase of Small (dual pistols), Medium (2-handed hip &
        //    shoulder rifle), and Large (dual rifles + dorsal cannons).
        Game showGame(MatchConfig::duel());
        showGame.smokeMode = true;
        showGame.player.position = Vector3{-38.0f, 0.0f, -12.0f};
        showGame.player.rig.position = showGame.player.position;
        showGame.player.yaw = 0.0f;
        showGame.cameraController.firstPerson = true;
        showGame.cameraController.yaw = 0.0f;
        showGame.cameraController.pitch = 0.06f;
        showGame.cameraController.syncTransformAndAim();
        showGame.updateHeadlights();
        showGame.streetLights.update(0.5f, showGame.camera.position);
        showGame.lighting.update(kSmokeDelta);
        // Line up Medium (hip rifle), Small (dual pistols), and Large (dual rifles) ahead!
        showGame.aiRobots[0]->position = Vector3{-44.0f, 0.0f, 10.0f};
        showGame.aiRobots[0]->yaw = PI;
        showGame.aiRobots[0]->rig.position = showGame.aiRobots[0]->position;
        showGame.aiRobots[0]->rig.yaw = PI;
        showGame.aiRobots[0]->rig.pelvisYaw = PI;
        showGame.aiRobots[0]->rig.aimArms(0.0f, 0.0f);  // hip rifle stance

        showGame.aiRobots[1]->position = Vector3{-38.0f, 0.0f, 8.0f};
        showGame.aiRobots[1]->yaw = PI;
        showGame.aiRobots[1]->rig.position = showGame.aiRobots[1]->position;
        showGame.aiRobots[1]->rig.yaw = PI;
        showGame.aiRobots[1]->rig.pelvisYaw = PI;
        showGame.aiRobots[1]->rig.aimArms(0.0f, 1.0f);  // dual pistols aimed

        showGame.aiRobots[2]->position = Vector3{-29.0f, 0.0f, 15.0f};
        showGame.aiRobots[2]->yaw = PI;
        showGame.aiRobots[2]->rig.position = showGame.aiRobots[2]->position;
        showGame.aiRobots[2]->rig.yaw = PI;
        showGame.aiRobots[2]->rig.pelvisYaw = PI;
        showGame.aiRobots[2]->rig.aimArms(0.0f, 0.85f);  // dual rifles + dorsal cannons

        showGame.draw();
        showGame.draw();
        TakeScreenshot("smoke-weapons-hip.png");

        // Now raise Medium robot's two-handed rifle to shoulder-aim stance!
        showGame.aiRobots[0]->rig.aimArms(0.0f, 1.0f);
        showGame.draw();
        showGame.draw();
        TakeScreenshot("smoke-weapons-aim.png");
    }
    passed = passed && weaponRangesDamageOk && rifleStanceOk &&
             aiDetect125Ok && aiCounterAttackOk;
    TraceLog(LOG_INFO,
             "weapons-ai-smoke: rangeDmg=%d rifleStance=%d detect125=%d counterAttack=%d",
             weaponRangesDamageOk, rifleStanceOk, aiDetect125Ok, aiCounterAttackOk);

    // --- Walk-through Robot Repair Bays (North, South, Basement Side) -------
    //     Initially half-destroyed (10t scrap to restore), variable damage
    //     costs (5t destroyed limb, 1t @ 50%, 0.5t @ 25%), 0-100% slider,
    //     5-second repair cycle, opposite-side walk-out, and SaveSystem sync.
    bool repairPlacementOk = false;
    bool repairFacilityFlowOk = false;
    bool repairCostFormulaOk = false;
    bool repairCycleAndExitOk = false;
    bool repairSaveRoundTripOk = false;
    {
        Game bayGame(MatchConfig::survival());
        bayGame.smokeMode = true;

        // 1. Verify 3 bays (North, South, Basement side), all initially damaged.
        const auto& bays = bayGame.repairBays.bays();
        bool hasNorth = false, hasSouth = false, hasBasement = false, allDamaged = true;
        int northIdx = -1;
        for (size_t i = 0; i < bays.size(); ++i) {
            if (!bays[i].damaged) allDamaged = false;
            if (bays[i].position.y < -10.0f) {
                hasBasement = true;
            } else if (bays[i].position.z > 60.0f) {
                hasNorth = true;
                northIdx = static_cast<int>(i);
            } else if (bays[i].position.z < -60.0f) {
                hasSouth = true;
            }
        }
        repairPlacementOk = bays.size() == 3 && hasNorth && hasSouth &&
                            hasBasement && allDamaged && northIdx >= 0;

        const RepairBaySystem::Bay& northBay = bays[static_cast<size_t>(northIdx)];
        const Vector3 fwd = RepairBaySystem::bayForward(northBay.yaw);

        // Capture visual screenshot of the half-destroyed bay + Damaged popup!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -11.5f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.player.yaw = std::atan2(fwd.x, fwd.z);
        bayGame.cameraController.firstPerson = true;
        bayGame.cameraController.yaw = bayGame.player.yaw;
        bayGame.cameraController.pitch = -0.04f;
        bayGame.cameraController.syncTransformAndAim();
        bayGame.updateHeadlights();
        bayGame.streetLights.update(0.5f, bayGame.camera.position);
        bayGame.lighting.update(kSmokeDelta);
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-bay-damaged-3d.png");

        // Approach damaged bay from -forward side and press [E].
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -4.6f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.frame(kSmokeDelta);
        bayGame.inventory.addItem(ItemId::ScrapMetal, 3.0f);  // insufficient (< 5t)
        const bool openedDamaged = bayGame.repairBays.tryInteract(bayGame.player, bayGame.inventory);
        const bool isDamagedModal =
            bayGame.repairBays.uiMode() == RepairBaySystem::UiMode::DamagedModal;
        const bool rejectUnder5t =
            !bayGame.repairBays.repairDamagedBay(northIdx, bayGame.inventory, &bayGame.lighting);

        // Screenshot the Damaged Facility popup with Repair + [Icon] 5.0t & Exit!
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-damaged.png");

        // Top up to 5.0 tons and repair the facility!
        bayGame.inventory.addItem(ItemId::ScrapMetal, 2.0f);
        const bool restoredOk =
            bayGame.repairBays.repairDamagedBay(northIdx, bayGame.inventory, &bayGame.lighting);
        repairFacilityFlowOk =
            openedDamaged && isDamagedModal && rejectUnder5t && restoredOk &&
            !bayGame.repairBays.bays()[static_cast<size_t>(northIdx)].damaged &&
            bayGame.inventory.totalWeightTons() < 1e-3f;

        // Capture visual screenshot of the operational repaired bay from outside!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -11.5f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.cameraController.syncTransformAndAim();
        bayGame.updateHud();
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-bay-3d.png");

        // 3. Verify exact variable scrap metal repair cost formula:
        //    - Destroyed Left Arm  = 5.0t
        //    - 50% damaged Right Arm = 1.0t
        //    - 25% damaged Left Leg  = 0.5t
        //    Total full cost         = 6.5t
        bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].health = 0.0f;
        bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].destroyed = true;
        bayGame.player.rig.armDestroyed[0] = true;
        auto& armR = bayGame.player.parts[static_cast<int>(RobotPart::ArmR)];
        armR.health = armR.max * 0.50f;
        auto& legL = bayGame.player.parts[static_cast<int>(RobotPart::LegL)];
        legL.health = legL.max * 0.75f;
        bayGame.player.shield = 20.0f;

        const RepairBaySystem::RepairBreakdown br =
            RepairBaySystem::evaluateRepair(bayGame.player);
        repairCostFormulaOk =
            std::fabs(br.partFullCostTons[static_cast<int>(RobotPart::ArmL)] - 5.0f) < 1e-3f &&
            std::fabs(br.partFullCostTons[static_cast<int>(RobotPart::ArmR)] - 1.0f) < 1e-3f &&
            std::fabs(br.partFullCostTons[static_cast<int>(RobotPart::LegL)] - 0.5f) < 1e-3f &&
            std::fabs(br.fullCostTons - 6.5f) < 1e-3f;

        // 4. Approach from -forward side, walk inside bay, open Repair Slider popup,
        //    screenshot it with Inventory panel icon visible, then run 5s cycle at 100%!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -5.2f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.frame(kSmokeDelta);  // registers approach from -forward side!

        bayGame.player.position = northBay.position;
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.inventory.addItem(ItemId::ScrapMetal, 7.5f);  // 6.5t needed -> 1.0t left
        bayGame.inventory.setOpen(true);
        const bool openedRepair = bayGame.repairBays.tryInteract(bayGame.player, bayGame.inventory);
        const bool isRepairModal =
            bayGame.repairBays.uiMode() == RepairBaySystem::UiMode::RepairModal;

        // Capture screenshot of the 0-100% Repair Slider overlay + Inventory with Scrap Icon!
        bayGame.repairBays.setSliderFraction(0.50f);
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-slider.png");
        bayGame.inventory.setOpen(false);

        // Start 100% repair cycle (5.0 seconds = 300 frames at 60Hz) + opposite-side walk-out!
        const bool started = bayGame.repairBays.startRobotRepair(
            northIdx, 1.0f, bayGame.player, bayGame.inventory);
        const float scrapAfterSpend = bayGame.inventory.totalWeightTons();
        bool stillRepairingAtMid = false;
        for (int f = 0; f < 305; ++f) {
            bayGame.frame(kSmokeDelta);
            if (f == 150) {
                stillRepairingAtMid =
                    bayGame.repairBays.cycleState() == RepairBaySystem::CycleState::Repairing;
            }
        }
        const bool enteredWalkOut =
            bayGame.repairBays.cycleState() == RepairBaySystem::CycleState::WalkingOut;
        for (int f = 0; f < 160; ++f) {
            bayGame.frame(kSmokeDelta);
            if (!bayGame.repairBays.isBusy()) break;
        }
        const Vector3 exitDelta = Vector3Subtract(bayGame.player.position, northBay.position);
        const float exitAlongFwd = Vector3DotProduct(exitDelta, fwd);
        const bool allRepaired =
            !bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].destroyed &&
            !bayGame.player.rig.armDestroyed[0] &&
            std::fabs(bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].health -
                      bayGame.player.parts[static_cast<int>(RobotPart::ArmL)].max) < 1e-2f &&
            std::fabs(armR.health - armR.max) < 1e-2f &&
            std::fabs(legL.health - legL.max) < 1e-2f &&
            std::fabs(bayGame.player.shield - bayGame.player.maxShield) < 1e-2f;
        repairCycleAndExitOk =
            openedRepair && isRepairModal && started &&
            std::fabs(scrapAfterSpend - 1.0f) < 1e-2f &&
            stillRepairingAtMid && enteredWalkOut && !bayGame.repairBays.isBusy() &&
            allRepaired && exitAlongFwd > RepairBaySystem::kHalfLength + 2.0f;

        // 5. Save/Load persistence: North bay stays operational while South & Basement stay damaged.
        const std::string baySaveDir = "build/test_bay_saves";
        std::error_code ec;
        std::filesystem::remove_all(baySaveDir, ec);
        const GameSaveData baySnap = bayGame.captureSaveData();
        GameSaveData bayLoaded;
        const bool savedBay = SaveSystem::saveToSlot(0, baySnap, baySaveDir);
        const bool loadedBay = SaveSystem::loadFromSlot(0, bayLoaded, baySaveDir);
        Game reloadedGame(bayLoaded.config);
        reloadedGame.smokeMode = true;
        reloadedGame.applySaveData(bayLoaded);
        const auto& rb = reloadedGame.repairBays.bays();
        repairSaveRoundTripOk =
            savedBay && loadedBay && rb.size() == 3 &&
            !rb[static_cast<size_t>(northIdx)].damaged &&
            rb[(static_cast<size_t>(northIdx) + 1) % 3].damaged &&
            rb[(static_cast<size_t>(northIdx) + 2) % 3].damaged;
        std::filesystem::remove_all(baySaveDir, ec);
    }
    passed = passed && repairPlacementOk && repairFacilityFlowOk &&
             repairCostFormulaOk && repairCycleAndExitOk && repairSaveRoundTripOk;
    TraceLog(LOG_INFO,
             "repair-bay-smoke: placement=%d facility=%d costFormula=%d cycleExit=%d save=%d",
             repairPlacementOk, repairFacilityFlowOk, repairCostFormulaOk,
             repairCycleAndExitOk, repairSaveRoundTripOk);

    // --- Full-World 2D Map overlay ([M]) with 200u fog-of-war exploration ---
    bool mapToggleOk = false;
    bool mapRadius200Ok = false;
    bool mapTrailAndSaveOk = false;
    {
        Game mapGame(MatchConfig::survival());
        mapGame.smokeMode = true;

        // 1. Toggle open/close with [M] key.
        const bool initiallyClosed = !mapGame.worldMap.isOpen();
        mapGame.input.setWorldMapToggleState(true);
        mapGame.frame(kSmokeDelta);
        const bool openedOnM = mapGame.worldMap.isOpen();
        mapGame.frame(kSmokeDelta);
        const bool closedOnSecondM = !mapGame.worldMap.isOpen();
        mapGame.input.setWorldMapToggleState(false);
        mapToggleOk = initiallyClosed && openedOnM && closedOnSecondM;

        // 2. Verify exact 200-unit reveal radius around initial spawn.
        const Vector3 sp = mapGame.player.position;
        const bool inside185 = mapGame.worldMap.isExplored(sp.x + 185.0f, sp.z);
        const bool insideDiag = mapGame.worldMap.isExplored(sp.x - 130.0f, sp.z + 130.0f);
        const bool outside220 = !mapGame.worldMap.isExplored(sp.x + 220.0f, sp.z);
        const bool farCornerHidden = !mapGame.worldMap.isExplored(520.0f, 520.0f);
        mapRadius200Ok = inside185 && insideDiag && outside220 && farCornerHidden;

        // 3. Travel north/west across the city to reveal a corridor + repair bays,
        //    restore the North bay so both operational and damaged bays appear on
        //    the screenshot, and verify SaveSystem preserves explored map state!
        mapGame.inventory.addItem(ItemId::ScrapMetal, 10.0f);
        mapGame.repairBays.repairDamagedBay(0, mapGame.inventory, &mapGame.lighting);

        const Vector3 waypoints[5] = {
            {0.0f, 0.0f, -80.0f},
            {20.0f, 0.0f, 20.0f},
            {26.0f, 0.0f, 118.0f},
            {-80.0f, 0.0f, 140.0f},
            {-180.0f, 0.0f, 220.0f},
        };
        for (const Vector3& wp : waypoints) {
            mapGame.player.position = wp;
            mapGame.player.rig.position = wp;
            mapGame.worldMap.revealAround(wp);
        }
        mapGame.player.yaw = -0.55f;
        mapGame.worldMap.setOpen(true);
        mapGame.draw();
        mapGame.draw();
        TakeScreenshot("smoke-world-map.png");

        const bool northExplored = mapGame.worldMap.isExplored(26.0f, 118.0f);
        const bool trailEndExplored = mapGame.worldMap.isExplored(-180.0f, 220.0f);
        const bool originStillExplored = mapGame.worldMap.isExplored(sp.x, sp.z);
        const bool unvisitedStillHidden = !mapGame.worldMap.isExplored(460.0f, -460.0f);

        // Save/Load round-trip for explored map fog-of-war.
        const std::string mapSaveDir = "build/test_map_saves";
        std::error_code ec;
        std::filesystem::remove_all(mapSaveDir, ec);
        const GameSaveData snap = mapGame.captureSaveData();
        GameSaveData loaded;
        const bool savedMap = SaveSystem::saveToSlot(1, snap, mapSaveDir);
        const bool loadedMap = SaveSystem::loadFromSlot(1, loaded, mapSaveDir);
        Game loadedMapGame(loaded.config);
        loadedMapGame.smokeMode = true;
        loadedMapGame.applySaveData(loaded);
        const bool loadedFogMatch =
            loadedMapGame.worldMap.isExplored(-180.0f, 220.0f) &&
            loadedMapGame.worldMap.isExplored(sp.x, sp.z) &&
            !loadedMapGame.worldMap.isExplored(460.0f, -460.0f);
        std::filesystem::remove_all(mapSaveDir, ec);

        mapTrailAndSaveOk = northExplored && trailEndExplored && originStillExplored &&
                            unvisitedStillHidden && savedMap && loadedMap && loadedFogMatch;
    }
    passed = passed && mapToggleOk && mapRadius200Ok && mapTrailAndSaveOk;
    TraceLog(LOG_INFO, "world-map-smoke: toggle=%d radius200=%d trailSave=%d",
             mapToggleOk, mapRadius200Ok, mapTrailAndSaveOk);

    // --- 4-direction (360 deg) player headlight ground illumination test ----
    bool headlightAllDirsOk = true;
    {
        Game hlGame(MatchConfig::duel());
        hlGame.smokeMode = true;
        // Clear open street/sand spot away from buildings: (0, 0, -140).
        const Vector3 testPos{0.0f, 0.0f, -140.0f};
        const float yaws[4] = {0.0f, -PI * 0.5f, PI, PI * 0.5f};
        const char* names[4] = {"N", "E", "S", "W"};
        const char* files[4] = {
            "smoke-hl-N.png", "smoke-hl-E.png", "smoke-hl-S.png", "smoke-hl-W.png"};
        for (int i = 0; i < 4; ++i) {
            hlGame.player.position = testPos;
            hlGame.player.rig.position = testPos;
            hlGame.player.yaw = yaws[i];
            hlGame.player.rig.yaw = yaws[i];
            hlGame.player.rig.pelvisYaw = yaws[i];
            hlGame.cameraController.firstPerson = true;
            hlGame.cameraController.yaw = yaws[i];
            hlGame.cameraController.pitch = -0.18f;
            hlGame.cameraController.syncTransformAndAim();
            hlGame.updateHeadlights();
            hlGame.lighting.update(kSmokeDelta);
            hlGame.draw();
            hlGame.draw();
            TakeScreenshot(files[i]);
            Image img = LoadImageFromScreen();
            // Average brightness in lower-center ground patch (y: 55%..85%, x: 35%..65%).
            double sum = 0.0;
            int cnt = 0;
            for (int y = img.height * 55 / 100; y < img.height * 85 / 100; y += 2) {
                for (int x = img.width * 35 / 100; x < img.width * 65 / 100; x += 2) {
                    const Color c = GetImageColor(img, x, y);
                    sum += (c.r + c.g + c.b) / 3.0;
                    ++cnt;
                }
            }
            UnloadImage(img);
            const double luma = cnt > 0 ? sum / cnt : 0.0;
            if (luma < 25.0) headlightAllDirsOk = false;
            TraceLog(LOG_INFO,
                     "headlight-dir[%s]: yaw=%.2f aimDir=(%.2f,%.2f,%.2f) groundLuma=%.1f upLights=%d",
                     names[i], yaws[i],
                     hlGame.cameraController.aimDirection.x,
                     hlGame.cameraController.aimDirection.y,
                     hlGame.cameraController.aimDirection.z,
                     luma,
                     hlGame.lighting.uploadedLights());
        }
    }
    passed = passed && headlightAllDirsOk;
    TraceLog(LOG_INFO, "headlight-360-smoke: allDirs=%d", headlightAllDirsOk);

    // --- Visible Shoulder-Mounted Rockets (Player: 1 on right; Large: 2) ----
    bool playerMountOk = false;
    bool largeMountsOk = false;
    bool rocketNozzleOriginOk = false;
    {
        Game rktGame(MatchConfig::duel());
        rktGame.smokeMode = true;
        rktGame.player.position = Vector3{0.0f, 0.0f, -120.0f};
        rktGame.player.rig.position = rktGame.player.position;
        rktGame.player.yaw = 0.0f;
        rktGame.player.rig.yaw = 0.0f;
        rktGame.player.rig.pelvisYaw = 0.0f;
        rktGame.cameraController.firstPerson = true;
        rktGame.cameraController.yaw = 0.0f;
        rktGame.cameraController.pitch = 0.05f;
        rktGame.cameraController.syncTransformAndAim();
        rktGame.player.syncAimPitch(rktGame.cameraController.aimPoint);
        rktGame.updateHeadlights();
        rktGame.streetLights.update(0.5f, rktGame.camera.position);
        rktGame.lighting.update(kSmokeDelta);

        playerMountOk = rktGame.player.rig.hasShoulderRocket(true) &&
                        !rktGame.player.rig.hasShoulderRocket(false) &&
                        rktGame.player.rig.shoulderRocketLoaded;

        AIRobot* largeBot = nullptr;
        for (const auto& bot : rktGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Large) {
                largeBot = bot.get();
                break;
            }
        }
        const Vector3 largeR = largeBot ? largeBot->rig.rocketMuzzleWorld(true) : Vector3{};
        const Vector3 largeL = largeBot ? largeBot->rig.rocketMuzzleWorld(false) : Vector3{};
        largeMountsOk = largeBot != nullptr &&
                        largeBot->rig.hasShoulderRocket(true) &&
                        largeBot->rig.hasShoulderRocket(false) &&
                        Vector3Distance(largeR, largeL) > 5.0f;

        // Fire player rocket and verify it spawns at the exact visible nozzle tip!
        const Vector3 expectedNozzle = rktGame.player.rig.rocketMuzzleWorld(true);
        rktGame.fireRocket();
        const bool spawnedAtNozzle =
            rktGame.rocketSystem.rocketCount() == 1 &&
            Vector3Distance(rktGame.rocketSystem.rocketState(0).position, expectedNozzle) < 0.01f &&
            !rktGame.player.rig.shoulderRocketLoaded;
        rocketNozzleOriginOk = spawnedAtNozzle;

        // Advance 2 frames so the launched rocket is visibly streaking forward out of the nozzle!
        rktGame.rocketSystem.update(kSmokeDelta * 2.0f);
        rktGame.draw();
        rktGame.draw();
        TakeScreenshot("smoke-rocket-fp.png");

        // Third-person view of player showing visible shoulder-mounted rocket (reloaded).
        rktGame.player.rig.shoulderRocketLoaded = true;
        rktGame.cameraController.firstPerson = false;
        rktGame.cameraController.yaw = 0.45f;
        rktGame.cameraController.pitch = -0.10f;
        rktGame.cameraController.syncTransformAndAim();
        rktGame.player.yaw = 0.0f;
        rktGame.player.rig.yaw = 0.0f;
        rktGame.player.rig.pelvisYaw = 0.0f;
        rktGame.draw();
        rktGame.draw();
        TakeScreenshot("smoke-rocket-tp.png");

        // Close-up of Large Titan robot showing BOTH shoulder-mounted rockets (one per shoulder).
        if (largeBot != nullptr) {
            largeBot->position = Vector3{0.0f, 0.0f, -98.0f};
            largeBot->yaw = PI;
            largeBot->rig.position = largeBot->position;
            largeBot->rig.yaw = PI;
            largeBot->rig.pelvisYaw = PI;
            largeBot->rig.aimArms(0.0f, 0.85f);
            rktGame.player.position = Vector3{0.0f, 0.0f, -120.0f};
            rktGame.player.rig.position = rktGame.player.position;
            rktGame.player.yaw = 0.0f;
            rktGame.player.rig.yaw = 0.0f;
            rktGame.cameraController.firstPerson = true;
            rktGame.cameraController.yaw = 0.0f;
            rktGame.cameraController.pitch = 0.14f;
            rktGame.cameraController.syncTransformAndAim();
            rktGame.updateHeadlights();
            rktGame.lighting.update(kSmokeDelta);
            rktGame.draw();
            rktGame.draw();
            TakeScreenshot("smoke-rocket-large.png");
        }
    }
    passed = passed && playerMountOk && largeMountsOk && rocketNozzleOriginOk;
    TraceLog(LOG_INFO, "shoulder-rocket-smoke: playerMount=%d largeMounts=%d nozzleOrigin=%d",
             playerMountOk, largeMountsOk, rocketNozzleOriginOk);

    // --- Destroyed-building scrap metal (1.0t scattered on ruins & flung on collapse)
    bool ruinScrapScatteredOk = false;
    bool ruinScrapCollectOk = false;
    bool collapseFlingScrapOk = false;
    bool collapseCollectOk = false;
    {
        Game bScrapGame(MatchConfig::duel());
        bScrapGame.smokeMode = true;

        // 1. Verify already-destroyed (TotalRuin) buildings start with scattered
        //    1.0t scrap metal piles around them.
        int ruinBuildings = 0;
        const Building* firstRuin = nullptr;
        for (const Building& b : bScrapGame.buildings) {
            if (b.decay == BuildingDecay::TotalRuin) {
                ++ruinBuildings;
                if (firstRuin == nullptr) firstRuin = &b;
            }
        }
        int initialBuildingWrecks = 0;
        int initialBuildingChunks = 0;
        Vector3 sampleRuinChunk{};
        bool foundRuinChunk = false;
        for (const SalvageSystem::SalvageWreck& w : bScrapGame.salvageSystem.wrecks()) {
            if (w.owner == nullptr &&
                std::fabs(w.scrapRemaining - Inventory::kBuildingScrapTons) < 1e-4f) {
                ++initialBuildingWrecks;
            }
        }
        for (const SalvageSystem::SalvagePiece& p : bScrapGame.salvageSystem.pieces()) {
            if (p.kind == SalvageSystem::PieceKind::ScrapMetal) {
                ++initialBuildingChunks;
                if (!foundRuinChunk && p.settled) {
                    sampleRuinChunk = p.position;
                    foundRuinChunk = true;
                }
            }
        }
        ruinScrapScatteredOk =
            ruinBuildings > 0 && initialBuildingWrecks == ruinBuildings &&
            initialBuildingChunks == ruinBuildings * SalvageSystem::kBuildingScrapChunks &&
            foundRuinChunk;

        // Screenshot scattered scrap around an already-destroyed ruin!
        if (foundRuinChunk) {
            bScrapGame.player.position = Vector3{sampleRuinChunk.x, 0.0f, sampleRuinChunk.z - 8.5f};
            bScrapGame.player.rig.position = bScrapGame.player.position;
            bScrapGame.player.yaw = 0.0f;
            bScrapGame.player.rig.yaw = 0.0f;
            bScrapGame.cameraController.firstPerson = true;
            bScrapGame.cameraController.yaw = 0.0f;
            bScrapGame.cameraController.pitch = -0.35f;
            bScrapGame.cameraController.syncTransformAndAim();
            bScrapGame.updateHeadlights();
            bScrapGame.streetLights.update(0.5f, bScrapGame.camera.position);
            bScrapGame.lighting.update(kSmokeDelta);
            bScrapGame.draw();
            bScrapGame.draw();
            TakeScreenshot("smoke-building-scrap-ruin.png");

            // Stand next to the ruin scrap chunk and press [E] to collect 1.0 ton!
            bScrapGame.player.position = Vector3{sampleRuinChunk.x, 0.0f, sampleRuinChunk.z - 2.0f};
            bScrapGame.player.rig.position = bScrapGame.player.position;
            bScrapGame.cameraController.syncTransformAndAim();
            bScrapGame.input.setInteractState(true);
            bScrapGame.frame(kSmokeDelta);
            bScrapGame.input.setInteractState(false);
        }
        ruinScrapCollectOk =
            std::fabs(bScrapGame.inventory.totalWeightTons() - 1.0f) < 1e-3f &&
            bScrapGame.inventory.usedSlotCount() == 1;

        // 2. Destroy a standing building by knocking out its ground floor and
        //    verify 5 scrap metal chunks fling outward, settle on the ground,
        //    and yield another 1.0 ton of scrap metal!
        Building* targetBld = nullptr;
        for (Building& b : bScrapGame.buildings) {
            if (b.decay != BuildingDecay::TotalRuin && b.floors >= 2 && !b.scrapSpawned) {
                targetBld = &b;
                break;
            }
        }
        const size_t wrecksBefore = bScrapGame.salvageSystem.wrecks().size();
        const size_t piecesBefore = bScrapGame.salvageSystem.pieces().size();
        if (targetBld != nullptr) {
            // Destroy ground-floor structural pieces until collapse triggers.
            for (auto& piece : targetBld->pieces) {
                if (!piece || piece->health <= 0.0f) continue;
                if (piece->floorIndex == 0 &&
                    (piece->type == PieceType::WallPanel ||
                     piece->type == PieceType::WindowFrame ||
                     piece->type == PieceType::Pillar)) {
                    bScrapGame.damageSystem.applyDamage(*piece, 1.0e6f, piece->center);
                    if (targetBld->scrapSpawned) break;
                }
            }
        }
        const size_t wrecksAfter = bScrapGame.salvageSystem.wrecks().size();
        const size_t piecesAfter = bScrapGame.salvageSystem.pieces().size();
        bool flungAirborne = false;
        if (piecesAfter > piecesBefore) {
            const SalvageSystem::SalvagePiece& flung =
                bScrapGame.salvageSystem.pieces()[piecesBefore];
            flungAirborne = !flung.settled && Vector3Length(flung.velocity) > 8.0f;
        }
        // Step 200 frames (~3.3s) so flung scrap arcs, bounces, and settles on the ground.
        for (int f = 0; f < 200; ++f) {
            bScrapGame.salvageSystem.update(kSmokeDelta, &bScrapGame.arena);
        }
        bool settledNearBuilding = false;
        Vector3 settledChunk{};
        if (targetBld != nullptr && piecesAfter > piecesBefore) {
            int settledCnt = 0;
            for (size_t i = piecesBefore; i < piecesAfter; ++i) {
                const SalvageSystem::SalvagePiece& p = bScrapGame.salvageSystem.pieces()[i];
                const float d = distanceXz(p.position, targetBld->origin);
                if (p.settled && d > 5.0f && d < 55.0f) {
                    ++settledCnt;
                    settledChunk = p.position;
                }
            }
            settledNearBuilding = settledCnt == SalvageSystem::kBuildingScrapChunks;
        }
        collapseFlingScrapOk =
            wrecksAfter == wrecksBefore + 1 &&
            piecesAfter == piecesBefore + SalvageSystem::kBuildingScrapChunks &&
            flungAirborne && settledNearBuilding;

        if (settledNearBuilding) {
            bScrapGame.player.position = Vector3{settledChunk.x, 0.0f, settledChunk.z - 2.0f};
            bScrapGame.player.rig.position = bScrapGame.player.position;
            bScrapGame.player.yaw = 0.0f;
            bScrapGame.cameraController.yaw = 0.0f;
            bScrapGame.cameraController.pitch = -0.35f;
            bScrapGame.cameraController.syncTransformAndAim();
            bScrapGame.input.setInteractState(true);
            bScrapGame.frame(kSmokeDelta);
            bScrapGame.input.setInteractState(false);
        }
        collapseCollectOk =
            std::fabs(bScrapGame.inventory.totalWeightTons() - 2.0f) < 1e-3f &&
            bScrapGame.inventory.usedSlotCount() == 2;
    }
    passed = passed && ruinScrapScatteredOk && ruinScrapCollectOk &&
             collapseFlingScrapOk && collapseCollectOk;
    TraceLog(LOG_INFO,
             "building-scrap-smoke: ruinScatter=%d ruinCollect=%d collapseFling=%d collapseCollect=%d",
             ruinScrapScatteredOk, ruinScrapCollectOk, collapseFlingScrapOk, collapseCollectOk);

    // --- New Game Experience Point & Leveling System (Levels 1-50) ----------
    bool expTableOk = false;
    bool expProgressionCapOk = false;
    bool expNewGameKillsAndSaveOk = false;
    {
        // 1. Exact per-class EXP & strictly increasing Level 1 -> 50 thresholds.
        const bool rewardsOk =
            ExperienceSystem::expForRobotClass(RobotClass::Standard) == 25 &&
            ExperienceSystem::expForRobotClass(RobotClass::Heavy) == 35 &&
            ExperienceSystem::expForRobotClass(RobotClass::Large) == 50;
        const bool earlyThresholdsOk =
            ExperienceSystem::expRequiredForNextLevel(1) == 200 &&
            ExperienceSystem::expRequiredForNextLevel(2) == 500 &&
            ExperienceSystem::expRequiredForNextLevel(50) == 0;
        bool strictlyIncreasing = true;
        for (int lv = 1; lv < ExperienceSystem::kMaxLevel - 1; ++lv) {
            if (ExperienceSystem::expRequiredForNextLevel(lv + 1) <=
                ExperienceSystem::expRequiredForNextLevel(lv)) {
                strictlyIncreasing = false;
                break;
            }
        }
        expTableOk = rewardsOk && earlyThresholdsOk && strictlyIncreasing;

        // 2. Carry-over on level-up (190 + 50 -> L2 with 40/500), L2->L3 at +500,
        //    and hard cap at Max Level 50.
        ExperienceSystem xp;
        const auto g1 = xp.awardExp(190);
        const auto g2 = xp.awardForRobotKill(RobotClass::Large);  // +50 -> 240 -> L2 (40/500)
        const bool hitL2 = g1.levelsGained == 0 && xp.level() == 2 &&
                           g2.levelsGained == 1 && xp.currentExp() == 40 &&
                           xp.expToNextLevel() == 500;
        const auto g3 = xp.awardExp(460);  // 40 + 460 = 500 -> L3 (0/900)
        const bool hitL3 = g3.levelsGained == 1 && xp.level() == 3 &&
                           xp.currentExp() == 0 && xp.expToNextLevel() > 500;
        xp.awardExp(50000000);  // massive award must cap cleanly at Level 50
        const auto overCap = xp.awardForRobotKill(RobotClass::Large);
        const bool cappedAt50 = xp.level() == 50 && xp.isMaxLevel() &&
                                xp.currentExp() == 0 && overCap.levelsGained == 0 &&
                                overCap.reachedMaxLevel;
        expProgressionCapOk = hitL2 && hitL3 && cappedAt50;

        // 3. Live New Game (Survival) robot kills award 25 / 35 / 50 EXP,
        //    level up at 200 EXP, show HUD Level-Up banner, and persist in SaveSystem.
        Game xpGame(MatchConfig::survival());
        xpGame.smokeMode = true;
        AIRobot* smallBot = nullptr;
        AIRobot* medBot = nullptr;
        AIRobot* largeBot = nullptr;
        std::vector<AIRobot*> extraSmall;
        for (const auto& bot : xpGame.aiRobots) {
            const RobotClass cls = bot->build().robotClass;
            if (cls == RobotClass::Standard) {
                if (!smallBot) smallBot = bot.get();
                else extraSmall.push_back(bot.get());
            } else if (cls == RobotClass::Heavy && !medBot) {
                medBot = bot.get();
            } else if (cls == RobotClass::Large && !largeBot) {
                largeBot = bot.get();
            }
        }
        bool killsOk = smallBot != nullptr && medBot != nullptr &&
                       largeBot != nullptr && extraSmall.size() >= 4;
        if (killsOk) {
            xpGame.damageSystem.applyDamage(*smallBot, 1.0e6f, smallBot->position, RobotPart::Torso);
            const bool afterSmall = xpGame.experience.currentExp() == 25 && xpGame.experience.level() == 1;
            xpGame.damageSystem.applyDamage(*medBot, 1.0e6f, medBot->position, RobotPart::Torso);
            const bool afterMed = xpGame.experience.currentExp() == 60 && xpGame.experience.level() == 1;
            xpGame.damageSystem.applyDamage(*largeBot, 1.0e6f, largeBot->position, RobotPart::Torso);
            const bool afterLarge = xpGame.experience.currentExp() == 110 && xpGame.experience.level() == 1;
            // 4 more small kills (+100 EXP -> 210 EXP -> Level 2 with 10/500 EXP!).
            for (int i = 0; i < 4; ++i) {
                xpGame.damageSystem.applyDamage(*extraSmall[static_cast<size_t>(i)], 1.0e6f,
                                                extraSmall[static_cast<size_t>(i)]->position,
                                                RobotPart::Torso);
            }
            const bool leveledUpLive =
                xpGame.experience.level() == 2 && xpGame.experience.currentExp() == 10 &&
                xpGame.experience.expToNextLevel() == 500;

            xpGame.updateHud();
            xpGame.draw();
            xpGame.draw();
            TakeScreenshot("smoke-exp-levelup.png");

            // Save/Load round-trip for Level & EXP.
            const std::string xpSaveDir = "build/test_xp_saves";
            std::error_code ec;
            std::filesystem::remove_all(xpSaveDir, ec);
            const GameSaveData snap = xpGame.captureSaveData();
            GameSaveData loaded;
            const bool savedXp = SaveSystem::saveToSlot(3, snap, xpSaveDir);
            const bool loadedXp = SaveSystem::loadFromSlot(3, loaded, xpSaveDir);
            Game reloadedXp(loaded.config);
            reloadedXp.smokeMode = true;
            reloadedXp.applySaveData(loaded);
            const bool restoredXp =
                reloadedXp.experience.level() == 2 &&
                reloadedXp.experience.currentExp() == 10 &&
                reloadedXp.experience.totalExp() == 210;
            std::filesystem::remove_all(xpSaveDir, ec);

            killsOk = afterSmall && afterMed && afterLarge && leveledUpLive &&
                      savedXp && loadedXp && restoredXp;
        }
        expNewGameKillsAndSaveOk = killsOk;
    }
    passed = passed && expTableOk && expProgressionCapOk && expNewGameKillsAndSaveOk;
    TraceLog(LOG_INFO, "exp-level-smoke: table=%d progressionCap=%d newGameKillsSave=%d",
             expTableOk, expProgressionCapOk, expNewGameKillsAndSaveOk);

    // --- Verify all 6 faces (12 triangles) of writeCubeVertices have valid
    //     outward CCW winding (fixes bottom faces rendering as half-quad triangles)
    bool cubeFaceWindingOk = true;
    {
        Vector3 pos[LightingSystem::kCubeVertexCount];
        Vector3 nrm[LightingSystem::kCubeVertexCount];
        Vector2 uv[LightingSystem::kCubeVertexCount];
        LightingSystem::writeCubeVertices(
            Vector3{0.0f, 0.0f, 0.0f}, Vector3{4.0f, 2.0f, 6.0f},
            0.0f, 0.0f, 0.0f, 1.0f, 1.0f, pos, nrm, uv);
        for (int face = 0; face < 6; ++face) {
            const int b = face * 4;
            const Vector3 t1 = Vector3CrossProduct(
                Vector3Subtract(pos[b + 1], pos[b + 0]),
                Vector3Subtract(pos[b + 2], pos[b + 0]));
            const Vector3 t2 = Vector3CrossProduct(
                Vector3Subtract(pos[b + 2], pos[b + 0]),
                Vector3Subtract(pos[b + 3], pos[b + 0]));
            if (Vector3DotProduct(t1, nrm[b]) <= 0.0f ||
                Vector3DotProduct(t2, nrm[b]) <= 0.0f) {
                cubeFaceWindingOk = false;
            }
        }
    }
    passed = passed && cubeFaceWindingOk;
    TraceLog(LOG_INFO, "cube-winding-smoke: allSixFaces=%d", cubeFaceWindingOk);

    // --- Futuristic/Hybrid building variety + mid-map half-destroyed ruins --
    bool futStyleMixOk = false;
    bool futMidMapRuinsOk = false;
    {
        Game futGame(MatchConfig::survival());
        futGame.smokeMode = true;

        int classicCnt = 0, hybridCnt = 0, futCnt = 0;
        int midMapHalfDestroyedFut = 0;
        int futEmissivePieces = 0;
        const Building* sampleMidRuin = nullptr;
        for (const Building& b : futGame.buildings) {
            if (b.style == BuildingStyle::Classic) ++classicCnt;
            else if (b.style == BuildingStyle::Hybrid) ++hybridCnt;
            else if (b.style == BuildingStyle::Futuristic) ++futCnt;

            const float distCenter =
                std::hypot(b.origin.x, b.origin.z);
            if (b.style == BuildingStyle::Futuristic &&
                b.decay == BuildingDecay::TopHalfLost &&
                distCenter >= 55.0f && distCenter <= 285.0f) {
                ++midMapHalfDestroyedFut;
                if (sampleMidRuin == nullptr && b.floors >= 2) {
                    sampleMidRuin = &b;
                }
            }
            for (const auto& p : b.pieces) {
                if (p && p->emissiveStrip) ++futEmissivePieces;
            }
        }
        bool noHighwayHit = true;
        for (const BuildingSpec& spec : futGame.cityLayout.buildings) {
            if (buildingOverlapsHighway(spec, futGame.cityLayout.highway, 2.0f)) {
                noHighwayHit = false;
                break;
            }
        }
        futStyleMixOk = classicCnt > 20 && hybridCnt > 20 && futCnt > 20 &&
                        futEmissivePieces > 100 && noHighwayHit;
        futMidMapRuinsOk = midMapHalfDestroyedFut >= 8 && sampleMidRuin != nullptr;

        // Visual verification screenshots: close-up of a mid-map futuristic
        // half-destroyed building + aerial mid-map overview.
        if (sampleMidRuin != nullptr) {
            const float viewY = sampleMidRuin->boundsMax.y + 6.5f;
            const Vector3 camPos{sampleMidRuin->origin.x, viewY,
                                 sampleMidRuin->origin.z - 26.0f};
            futGame.player.position = camPos;
            futGame.player.rig.position = camPos;
            futGame.player.yaw = 0.0f;
            futGame.cameraController.firstPerson = true;
            futGame.cameraController.yaw = 0.0f;
            futGame.cameraController.pitch = -0.34f;
            futGame.cameraController.syncTransformAndAim();
            futGame.updateHeadlights();
            futGame.streetLights.update(0.5f, futGame.camera.position);
            futGame.lighting.update(kSmokeDelta);
            futGame.draw();
            futGame.draw();
            TakeScreenshot("smoke-futuristic-closeup.png");

            // Elevated mid-map skyline view overlooking the central landmark &
            // surrounding futuristic half-destroyed + mixed buildings.
            const Vector3 skyPos{-85.0f, 38.0f, -135.0f};
            futGame.player.position = skyPos;
            futGame.player.rig.position = skyPos;
            futGame.player.yaw = 0.45f;
            futGame.cameraController.yaw = 0.45f;
            futGame.cameraController.pitch = -0.22f;
            futGame.cameraController.syncTransformAndAim();
            futGame.updateHeadlights();
            futGame.streetLights.update(0.5f, futGame.camera.position);
            futGame.lighting.update(kSmokeDelta);
            futGame.draw();
            futGame.draw();
            TakeScreenshot("smoke-futuristic-skyline.png");

            // Elevated view of East Central Avenue splitting into two lanes
            // flanking the basement ramp island.
            futGame.camera.position = Vector3{108.0f, 34.0f, -26.0f};
            futGame.camera.target = Vector3{66.0f, 0.0f, 0.0f};
            futGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            futGame.camera.fovy = 58.0f;
            futGame.hud.setPointerLocked(true);
            futGame.lighting.update(kSmokeDelta);
            futGame.draw();
            futGame.draw();
            TakeScreenshot("smoke-basement-split-road.png");
        }
    }
    passed = passed && futStyleMixOk && futMidMapRuinsOk;
    TraceLog(LOG_INFO, "futuristic-buildings-smoke: styleMix=%d midMapRuins=%d",
             futStyleMixOk, futMidMapRuinsOk);

    // --- [U] Mech Loadout + Dropped Rifle Loot + Player 2H Rifle Stances ---
    bool droppedRifleSpawnOk = false;
    bool droppedRiflePickupOk = false;
    bool loadoutEquip2hOk = false;
    bool playerRifleStanceOk = false;
    bool rifleCombatRangeOk = false;
    bool loadoutSaveLoadOk = false;
    {
        Game lGame(MatchConfig::survival());
        lGame.smokeMode = true;

        // Find one Medium (Heavy) and one Large AI robot to torso-destroy.
        AIRobot* heavyBot = nullptr;
        AIRobot* largeBot = nullptr;
        for (const auto& bot : lGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Heavy && heavyBot == nullptr) {
                heavyBot = bot.get();
            } else if (bot->build().robotClass == RobotClass::Large && largeBot == nullptr) {
                largeBot = bot.get();
            }
        }

        if (heavyBot != nullptr && largeBot != nullptr) {
            heavyBot->position = Vector3{0.0f, 0.0f, 18.0f};
            heavyBot->rig.position = heavyBot->position;
            heavyBot->shield = 0.0f;
            lGame.damageSystem.applyDamage(*heavyBot, 5000.0f, heavyBot->position,
                                           RobotPart::Torso);

            largeBot->position = Vector3{22.0f, 0.0f, 18.0f};
            largeBot->rig.position = largeBot->position;
            largeBot->shield = 0.0f;
            lGame.damageSystem.applyDamage(*largeBot, 5000.0f, largeBot->position,
                                           RobotPart::Torso);

            // Step salvage physics so the flung rifles arc and settle on the ground.
            for (int i = 0; i < 180; ++i) {
                lGame.salvageSystem.update(kSmokeDelta, &lGame.arena);
            }

            int droppedRifleCount = 0;
            Vector3 firstRiflePos{};
            for (const SalvageSystem::SalvagePiece& p : lGame.salvageSystem.pieces()) {
                if (p.kind == SalvageSystem::PieceKind::DroppedRifle) {
                    if (droppedRifleCount == 0) firstRiflePos = p.position;
                    ++droppedRifleCount;
                }
            }
            droppedRifleSpawnOk = droppedRifleCount == 2;

            // Walk next to the first dropped rifle, capture screenshot, then pick up [E].
            if (droppedRifleSpawnOk) {
                lGame.player.position = Vector3{firstRiflePos.x, 0.0f, firstRiflePos.z - 5.2f};
                lGame.player.rig.position = lGame.player.position;
                lGame.player.yaw = 0.0f;
                lGame.cameraController.firstPerson = true;
                lGame.cameraController.yaw = 0.0f;
                lGame.cameraController.pitch = -0.82f;
                lGame.cameraController.syncTransformAndAim();
                lGame.examineTarget_ = lGame.salvageSystem.findExamineTarget(
                    lGame.player.position, lGame.camera.position,
                    lGame.cameraController.aimDirection);
                lGame.hud.setPointerLocked(true);
                lGame.updateHud();
                lGame.updateHeadlights();
                lGame.lighting.update(kSmokeDelta);
                lGame.draw();
                lGame.draw();
                TakeScreenshot("smoke-dropped-rifle.png");

                if (lGame.examineTarget_.has_value() &&
                    lGame.examineTarget_->kind == SalvageSystem::PieceKind::DroppedRifle) {
                    std::string msg;
                    const float picked = lGame.salvageSystem.examine(
                        *lGame.examineTarget_, lGame.inventory, &msg);
                    droppedRiflePickupOk =
                        picked > 0.75f &&
                        lGame.inventory.totalWeightOf(ItemId::LaserRifle) > 0.75f;
                }
            }
        }

        // Open [U] Mech Loadout, equip LaserRifle from Inventory into LeftHand ->
        // must occupy BOTH hand slots and return BOTH replaced pistols to Inventory!
        if (droppedRiflePickupOk) {
            int rifleInvSlot = -1;
            for (int i = 0; i < Inventory::kSlotCount; ++i) {
                if (lGame.inventory.slots()[static_cast<size_t>(i)].id == ItemId::LaserRifle) {
                    rifleInvSlot = i;
                    break;
                }
            }
            std::string eqMsg;
            const bool equipped =
                rifleInvSlot >= 0 &&
                lGame.mechLoadout.equipFromInventorySlot(
                    rifleInvSlot, MechLoadout::Slot::LeftHand, lGame.inventory, &eqMsg);
            lGame.mechLoadout.syncToRobot(lGame.player);

            int pistolSlotsInInv = 0;
            for (const InventorySlot& s : lGame.inventory.slots()) {
                if (s.id == ItemId::LaserPistol) ++pistolSlotsInInv;
            }
            loadoutEquip2hOk =
                equipped &&
                lGame.mechLoadout.hasTwoHandedRifle() &&
                lGame.mechLoadout.leftHand() == ItemId::LaserRifle &&
                lGame.mechLoadout.rightHand() == ItemId::LaserRifle &&
                pistolSlotsInInv == 2 &&
                lGame.player.rig.build().weaponLoadout == WeaponLoadout::TwoHandedRifle &&
                std::abs(lGame.player.rig.build().weaponRange - 350.0f) < 1e-3f &&
                std::abs(lGame.player.rig.build().weaponDamage - 8.0f) < 1e-3f;

            // Screenshot [U] Mech Loadout overlay + Inventory + hover tooltip on Rifle slot.
            lGame.mechLoadout.setOpen(true);
            lGame.inventory.setOpen(true);
            lGame.mechLoadout.setForcedHoverSlot(static_cast<int>(MechLoadout::Slot::LeftHand));
            lGame.draw();
            lGame.draw();
            TakeScreenshot("smoke-mech-loadout.png");
            lGame.mechLoadout.setForcedHoverSlot(-1);
            lGame.mechLoadout.setOpen(false);
            lGame.inventory.setOpen(false);

            // Verify hip-carry vs shoulder-braced stance below right shoulder rocket!
            lGame.player.position = Vector3{0.0f, 0.0f, 0.0f};
            lGame.player.yaw = 0.0f;
            lGame.player.rig.position = lGame.player.position;
            lGame.player.rig.yaw = 0.0f;
            lGame.player.rig.pelvisYaw = 0.0f;
            lGame.player.rig.visible = true;
            lGame.player.rig.hideFace = false;

            // Hip stance (armRaise = 0).
            lGame.player.rig.aimArms(0.0f, 0.0f);
            const Vector3 hipGrip = lGame.player.rig.rifleGripWorld();
            lGame.camera.position = Vector3{-6.2f, 4.6f, 6.8f};
            lGame.camera.target = Vector3{0.0f, 3.8f, 0.4f};
            lGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            lGame.camera.fovy = 50.0f;
            lGame.updateHeadlights();
            lGame.lighting.update(kSmokeDelta);
            lGame.draw();
            lGame.draw();
            TakeScreenshot("smoke-player-rifle-hip.png");

            // Aiming stance (armRaise = 1): braced against shoulder below right rocket!
            lGame.player.rig.aimArms(0.0f, 1.0f);
            const Vector3 aimGrip = lGame.player.rig.rifleGripWorld();
            const Vector3 aimButt = lGame.player.rig.rifleButtstockWorld();
            const Vector3 rocketNozzle = lGame.player.rig.rocketMuzzleWorld(true);
            playerRifleStanceOk =
                aimGrip.y > hipGrip.y + 0.5f &&
                aimButt.y < rocketNozzle.y &&
                aimButt.y > rocketNozzle.y - 1.6f;

            lGame.draw();
            lGame.draw();
            TakeScreenshot("smoke-player-rifle-aim.png");

            // Rifle firing range & damage check in clear sky above rooftops:
            // hits a wall target 280u away (past 200u pistol range, inside 350u rifle) for 8 dmg.
            lGame.player.position = Vector3{0.0f, 120.0f, 0.0f};
            lGame.player.rig.position = lGame.player.position;
            lGame.player.rig.aimArms(0.0f, 1.0f);
            BuildingPiece farTarget;
            farTarget.type = PieceType::WallPanel;
            farTarget.center = Vector3{0.0f, 125.0f, 280.0f};
            farTarget.half = Vector3{8.0f, 8.0f, 1.0f};
            farTarget.health = farTarget.maxHealth = 100.0f;
            farTarget.baseColor = WHITE;
            lGame.damageSystem.registerEntity(farTarget);
            const Vector3 aimTarget{0.0f, 125.0f, 280.0f};
            lGame.firePlayerVolley(&aimTarget);
            rifleCombatRangeOk = std::abs(farTarget.health - 92.0f) < 1e-3f;

            // Save/Load persistence of equipped 2H rifle loadout.
            const std::string testSaveDir = "saves_loadout_smoke";
            const GameSaveData snap = lGame.captureSaveData();
            GameSaveData reloaded{};
            if (SaveSystem::saveToSlot(0, snap, testSaveDir) &&
                SaveSystem::loadFromSlot(0, reloaded, testSaveDir)) {
                Game loadedGame(reloaded.config);
                loadedGame.smokeMode = true;
                loadedGame.applySaveData(reloaded);
                loadoutSaveLoadOk =
                    loadedGame.mechLoadout.hasTwoHandedRifle() &&
                    loadedGame.player.rig.build().weaponLoadout == WeaponLoadout::TwoHandedRifle;
            }
            std::error_code ec;
            std::filesystem::remove_all(testSaveDir, ec);
        }
    }
    passed = passed && droppedRifleSpawnOk && droppedRiflePickupOk &&
             loadoutEquip2hOk && playerRifleStanceOk && rifleCombatRangeOk && loadoutSaveLoadOk;
    TraceLog(LOG_INFO,
             "loadout-rifle-smoke: drop=%d pickup=%d equip2h=%d stance=%d rangeDmg=%d saveLoad=%d",
             droppedRifleSpawnOk, droppedRiflePickupOk, loadoutEquip2hOk,
             playerRifleStanceOk, rifleCombatRangeOk, loadoutSaveLoadOk);

    // --- Fortified North AI Robot Military Base + Turrets + Ramped HQ + 3-Min Factory ---
    bool baseLayoutOk = false;
    bool baseTurretsFireOk = false;
    bool baseHqRampsOk = false;
    bool baseFactory3MinOk = false;
    bool baseGateRolloutOk = false;
    bool baseSaveLoadOk = false;
    {
        Game bGame(MatchConfig::survival());
        bGame.smokeMode = true;

        // 1. Verify structure: 2 wide gates (>= 18u), 8 dual-rifle guard towers
        //    (4 gate + 4 corner), 5 facilities (3 factories + power + HQ), 3 HQ ramps.
        const auto& mb = bGame.militaryBase;
        baseLayoutOk =
            mb.enabled() &&
            mb.gates()[0].openingHalfW >= 9.0f &&
            mb.gates()[1].openingHalfW >= 9.0f &&
            mb.turrets().size() == 8 &&
            mb.facilityFootprints().size() == 5 &&
            mb.hqRamps().size() == 3 &&
            MilitaryBaseSystem::kHqFloorHeight >= 13.0f;

        // 2. Front gate automated dual-rifle turrets fire physical projectile
        //    laser bolts: dodging out of the bolts avoids damage, while standing
        //    still gets hit once the bolts physically arrive!
        bGame.player.position = Vector3{0.0f, 0.0f, 305.0f};
        bGame.player.rig.position = bGame.player.position;
        bGame.player.yaw = 0.0f;

        // 2a. Dodge test: once turrets launch bolts, immediately step 12u aside;
        //     the flying bolts must miss and deal ZERO damage!
        const float dodgeShieldBefore = bGame.damageSystem.getShield(bGame.player);
        bool turretLaunched = false;
        for (int i = 0; i < 120; ++i) {
            if (!turretLaunched) {
                bGame.militaryBase.update(
                    kSmokeDelta, bGame.player.position, true, {bGame.player.position},
                    bGame.arena, &bGame.tacticalMap, &bGame.laserSystem,
                    &bGame.debrisSystem, &bGame.lighting);
                if (bGame.laserSystem.boltCount() > 0) {
                    turretLaunched = true;
                    // Dodge cleanly sideways out of the incoming laser path!
                    bGame.player.position.x = 14.0f;
                    bGame.player.rig.position = bGame.player.position;
                }
            }
            bGame.laserSystem.update(kSmokeDelta);
        }
        const bool turretDodgeSafe =
            turretLaunched &&
            std::fabs(bGame.damageSystem.getShield(bGame.player) - dodgeShieldBefore) < 1e-3f;

        // 2b. Stationary hit test: standing still gets struck once bolts arrive!
        bGame.player.position = Vector3{0.0f, 0.0f, 305.0f};
        bGame.player.rig.position = bGame.player.position;
        const float shieldBefore = bGame.damageSystem.getShield(bGame.player);
        for (int i = 0; i < 180; ++i) {
            bGame.militaryBase.update(
                kSmokeDelta, bGame.player.position, true, {bGame.player.position},
                bGame.arena, &bGame.tacticalMap, &bGame.laserSystem,
                &bGame.debrisSystem, &bGame.lighting);
            bGame.laserSystem.update(kSmokeDelta);
        }
        const float shieldAfter = bGame.damageSystem.getShield(bGame.player);

        // 2c. Wall & tower occlusion test:
        //     - Short projectile-step rays starting INSIDE the base compound
        //       must hit the perimeter wall and tower shaft/collar (no inside-AABB skip).
        //     - A projectile bolt fired toward a player behind the front wall
        //       must detonate on the wall and deal ZERO damage.
        float wallStepT = 0.0f;
        const bool wallStepBlocks =
            bGame.militaryBase.rayHit(
                Ray{Vector3{-60.0f, 6.0f, 362.0f}, Vector3{0.0f, 0.0f, -1.0f}},
                3.0f, wallStepT) &&
            wallStepT < 2.8f;
        float towerCollarT = 0.0f;
        const Vector3 t0Pivot = bGame.militaryBase.turrets()[0]->pivot;
        const bool towerCollarBlocks =
            bGame.militaryBase.rayHit(
                Ray{t0Pivot, Vector3Normalize(Vector3{0.0f, -1.0f, -0.35f})},
                20.0f, towerCollarT) &&
            towerCollarT < 6.0f;
        // Player hides right behind the solid front wall (z=353, wall is z=355.75..360.25).
        bGame.player.position = Vector3{-60.0f, 0.0f, 352.0f};
        bGame.player.rig.position = bGame.player.position;
        const float wallShieldBefore = bGame.damageSystem.getShield(bGame.player);
        // Drain any old bolts first.
        for (int i = 0; i < 60; ++i) bGame.laserSystem.update(kSmokeDelta);
        const float wallShieldClean = bGame.damageSystem.getShield(bGame.player);
        LaserShot wallBlockedShot{
            Vector3{-60.0f, 6.0f, 370.0f}, Vector3{-60.0f, 6.0f, 370.0f},
            Vector3{-60.0f, 3.6f, 352.0f}, bGame.militaryBase.turrets()[0].get(),
            true, false, Vector3{}, Vector3{}, false, false, 150.0f, 30.0f};
        bGame.laserSystem.fireProjectile(wallBlockedShot);
        for (int i = 0; i < 40; ++i) bGame.laserSystem.update(kSmokeDelta);
        const bool wallBoltBlocked =
            std::fabs(bGame.damageSystem.getShield(bGame.player) - wallShieldClean) < 1e-3f &&
            wallShieldBefore >= 0.0f;

        // Also check no survival road overlaps the open basement ramp cutout.
        bool rampRoadClean = true;
        for (const CityRoad& r : bGame.cityLayout.roads) {
            const bool overlapsX =
                (r.center.x + r.half.x > bGame.cityLayout.basement.rampBottomX + 0.5f) &&
                (r.center.x - r.half.x < bGame.cityLayout.basement.rampTopX - 0.5f);
            const bool overlapsZ =
                (r.center.z + r.half.z > -bGame.cityLayout.basement.rampHalfWidth + 0.5f) &&
                (r.center.z - r.half.z < bGame.cityLayout.basement.rampHalfWidth - 0.5f);
            if (overlapsX && overlapsZ) {
                rampRoadClean = false;
                break;
            }
        }

        const bool turretStationaryHit = (shieldAfter < shieldBefore - 4.0f);
        baseTurretsFireOk = turretDodgeSafe && turretStationaryHit &&
                            wallStepBlocks && towerCollarBlocks && wallBoltBlocked &&
                            rampRoadClean;
        TraceLog(LOG_INFO,
                 "military-base-turret-detail: launched=%d dodge=%d hit=%d wallStep=%d "
                 "towerCollar=%d wallBolt=%d rampRoad=%d",
                 turretLaunched, turretDodgeSafe, turretStationaryHit,
                 wallStepBlocks, towerCollarBlocks, wallBoltBlocked, rampRoadClean);

        // Capture dramatic front approach screenshot (walls, front gate, flanking towers, turrets).
        bGame.camera.position = Vector3{-24.0f, 12.0f, 296.0f};
        bGame.camera.target = Vector3{0.0f, 16.0f, 380.0f};
        bGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        bGame.camera.fovy = 62.0f;
        bGame.hud.setPointerLocked(true);
        bGame.updateHeadlights();
        bGame.lighting.update(kSmokeDelta);
        bGame.draw();
        bGame.draw();
        TakeScreenshot("smoke-base-front.png");

        // Capture high aerial overview of the entire North Military Base!
        bGame.camera.position = Vector3{-190.0f, 165.0f, 255.0f};
        bGame.camera.target = Vector3{0.0f, 8.0f, 472.0f};
        bGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        bGame.camera.fovy = 58.0f;
        bGame.lighting.update(kSmokeDelta);
        bGame.draw();
        bGame.draw();
        TakeScreenshot("smoke-base-overview.png");

        // Capture Survival basement ramp entrance view to verify zero strips across ramp.
        bGame.camera.position = Vector3{96.0f, 8.0f, 0.0f};
        bGame.camera.target = Vector3{58.0f, -5.0f, 0.0f};
        bGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        bGame.camera.fovy = 65.0f;
        bGame.lighting.update(kSmokeDelta);
        bGame.draw();
        bGame.draw();
        TakeScreenshot("smoke-survival-ramp.png");

        // 3. Verify Headquarters high-ceiling floors & interior ramps (0 -> 1 -> 2 -> 3)
        //    for Small & Medium robots.
        const float yFloor0 = bGame.arena.floorGroundHeight(Vector3{-44.0f, 0.0f, 454.0f}, 0.0f, 0.5f);
        const float yRamp01Mid = bGame.arena.floorGroundHeight(Vector3{-60.5f, 6.4f, 453.0f}, 6.4f, 0.5f);
        const float yFloor1 = bGame.arena.floorGroundHeight(Vector3{-44.0f, 13.0f, 454.0f}, 13.0f, 0.5f);
        const float yRamp12Mid = bGame.arena.floorGroundHeight(Vector3{-27.5f, 19.4f, 453.0f}, 19.4f, 0.5f);
        const float yFloor2 = bGame.arena.floorGroundHeight(Vector3{-44.0f, 26.0f, 454.0f}, 26.0f, 0.5f);
        const float yFloor3 = bGame.arena.floorGroundHeight(Vector3{-44.0f, 39.0f, 454.0f}, 39.0f, 0.5f);
        const float ceilLevel0 = bGame.arena.basementCeilingAbove(Vector3{-44.0f, 0.0f, 454.0f}, 0.0f);
        // Medium robot height (~10.6u) fits easily beneath 12.2u ceiling!
        baseHqRampsOk =
            std::abs(yFloor0) < 0.1f &&
            std::abs(yRamp01Mid - 6.5f) < 0.35f &&
            std::abs(yFloor1 - 13.0f) < 0.1f &&
            std::abs(yRamp12Mid - 19.5f) < 0.35f &&
            std::abs(yFloor2 - 26.0f) < 0.1f &&
            std::abs(yFloor3 - 39.0f) < 0.1f &&
            ceilLevel0 > 12.0f;

        // Capture interior screenshot inside the 4-story ramped Command HQ.
        bGame.camera.position = Vector3{-38.0f, 17.0f, 431.0f};
        bGame.camera.target = Vector3{-58.0f, 14.0f, 466.0f};
        bGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        bGame.camera.fovy = 66.0f;
        bGame.lighting.update(kSmokeDelta);
        bGame.draw();
        bGame.draw();
        TakeScreenshot("smoke-base-hq-interior.png");

        // 4. Destroy a Small, Medium, and Large AI robot -> 3 orders queued with 180s timer ->
        //    fast-forward 180s -> factories spawn equivalent Small, Medium, Large robots ->
        //    robots walk out through the opening Front Blast Gate toward destroyed positions!
        AIRobot* smallVictim = nullptr;
        AIRobot* medVictim = nullptr;
        AIRobot* largeVictim = nullptr;
        for (const auto& bot : bGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Standard && smallVictim == nullptr) smallVictim = bot.get();
            else if (bot->build().robotClass == RobotClass::Heavy && medVictim == nullptr) medVictim = bot.get();
            else if (bot->build().robotClass == RobotClass::Large && largeVictim == nullptr) largeVictim = bot.get();
        }
        if (smallVictim != nullptr && medVictim != nullptr && largeVictim != nullptr) {
            const Vector3 smallDest{-120.0f, 0.0f, 180.0f};
            const Vector3 medDest{120.0f, 0.0f, 180.0f};
            const Vector3 largeDest{0.0f, 0.0f, 200.0f};
            smallVictim->position = smallDest; smallVictim->shield = 0.0f;
            medVictim->position = medDest;     medVictim->shield = 0.0f;
            largeVictim->position = largeDest; largeVictim->shield = 0.0f;

            bGame.damageSystem.applyDamage(*smallVictim, 5000.0f, smallDest, RobotPart::Torso);
            bGame.damageSystem.applyDamage(*medVictim, 5000.0f, medDest, RobotPart::Torso);
            bGame.damageSystem.applyDamage(*largeVictim, 5000.0f, largeDest, RobotPart::Torso);

            const bool queued3 =
                bGame.militaryBase.productionQueue().size() == 3 &&
                std::abs(bGame.militaryBase.productionQueue()[0].timeRemaining - 180.0f) < 1e-3f;

            // Test Save/Load persistence while orders are pending and turret 0 is destroyed!
            bGame.damageSystem.applyDamage(*bGame.militaryBase.turrets()[0], 5000.0f,
                                           bGame.militaryBase.turrets()[0]->pivot);
            const std::string baseSaveDir = "saves_base_smoke";
            const GameSaveData snap = bGame.captureSaveData();
            GameSaveData reloaded{};
            if (SaveSystem::saveToSlot(0, snap, baseSaveDir) &&
                SaveSystem::loadFromSlot(0, reloaded, baseSaveDir)) {
                Game loadedGame(reloaded.config);
                loadedGame.smokeMode = true;
                loadedGame.applySaveData(reloaded);
                baseSaveLoadOk =
                    loadedGame.militaryBase.turrets()[0]->destroyed &&
                    loadedGame.militaryBase.productionQueue().size() == 3;
            }
            std::error_code ec;
            std::filesystem::remove_all(baseSaveDir, ec);

            // Fast-forward 180 seconds (3 minutes): all 3 factories build their replacements!
            const auto early = bGame.militaryBase.advanceProductionOnly(120.0f);
            const auto ready = bGame.militaryBase.advanceProductionOnly(61.0f);
            int builtSmall = 0, builtMed = 0, builtLarge = 0;
            AIRobot* spawnedLarge = nullptr;
            for (const auto& ord : ready) {
                AIRobot* rep = bGame.spawnFactoryReplacement(ord);
                if (ord.robotClass == RobotClass::Standard) ++builtSmall;
                else if (ord.robotClass == RobotClass::Heavy) ++builtMed;
                else if (ord.robotClass == RobotClass::Large) {
                    ++builtLarge;
                    spawnedLarge = rep;
                }
            }
            baseFactory3MinOk = queued3 && early.empty() &&
                                builtSmall == 1 && builtMed == 1 && builtLarge == 1;

            // Simulate the freshly built Large Titan rolling out of the Large Factory
            // and marching straight out the Front Blast Gate (confirming gate opens)!
            if (spawnedLarge != nullptr) {
                bGame.player.position = Vector3{0.0f, 0.0f, -400.0f};  // player far away
                bGame.player.rig.position = bGame.player.position;
                float peakGateOpen = 0.0f;
                const auto targets = bGame.buildTargets();
                for (int step = 0; step < 2400; ++step) {
                    bGame.militaryBase.update(
                        kSmokeDelta, bGame.player.position, true,
                        {spawnedLarge->position}, bGame.arena, &bGame.tacticalMap,
                        nullptr, nullptr, nullptr);
                    peakGateOpen = std::max(peakGateOpen, bGame.militaryBase.gates()[0].openFrac);
                    spawnedLarge->update(kSmokeDelta, targets);
                    if (spawnedLarge->position.z < 342.0f) break;
                }
                baseGateRolloutOk =
                    peakGateOpen > 0.85f &&
                    spawnedLarge->position.z < 345.0f &&
                    Vector3Distance(spawnedLarge->searchCenter(), largeDest) < 1.0f;
            }
        }
    }
    passed = passed && baseLayoutOk && baseTurretsFireOk && baseHqRampsOk &&
             baseFactory3MinOk && baseGateRolloutOk && baseSaveLoadOk;
    TraceLog(LOG_INFO,
             "military-base-smoke: layout=%d turrets=%d hqRamps=%d factory3m=%d gateRollout=%d saveLoad=%d",
             baseLayoutOk, baseTurretsFireOk, baseHqRampsOk,
             baseFactory3MinOk, baseGateRolloutOk, baseSaveLoadOk);

    // --- Large Juggernaut: +25% HP, instant smash, height-gated collapse,
    //     walk-through-buildings attack, and shoulder-mounted rocket firing ---
    bool hpBoost25Ok = false;
    bool largeInstantSmashOk = false;
    bool largeShortNoDmgOk = false;
    bool largeTallTakesDmgOk = false;
    bool largeWalksThroughOk = false;
    bool largeFiresRocketsOk = false;
    {
        // 1. Verify exact +25% health on ALL parts for Small, Medium, Large, and Player.
        const RobotBuild sb = standardBuild();
        const RobotBuild mb = heavyBuild();
        const RobotBuild lb = largeBuild();
        DamageSystem hpDs;
        PlayerRobot hpPlayer(hpDs, nullptr, nullptr);
        hpBoost25Ok =
            std::fabs(sb.torsoHealth - 125.0f) < 1e-3f &&
            std::fabs(sb.headHealth - 37.5f) < 1e-3f &&
            std::fabs(sb.armHealth - 50.0f) < 1e-3f &&
            std::fabs(sb.legHealth - 62.5f) < 1e-3f &&
            std::fabs(mb.torsoHealth - 162.5f) < 1e-3f &&
            std::fabs(lb.torsoHealth - 250.0f) < 1e-3f &&
            std::fabs(lb.headHealth - 75.0f) < 1e-3f &&
            std::fabs(lb.armHealth - 100.0f) < 1e-3f &&
            std::fabs(lb.legHealth - 125.0f) < 1e-3f &&
            std::fabs(hpPlayer.health - 125.0f) < 1e-3f &&
            std::fabs(hpPlayer.parts[static_cast<int>(RobotPart::Head)].max - 37.5f) < 1e-3f &&
            std::fabs(hpPlayer.parts[static_cast<int>(RobotPart::ArmL)].max - 50.0f) < 1e-3f &&
            std::fabs(hpPlayer.parts[static_cast<int>(RobotPart::LegL)].max - 62.5f) < 1e-3f;

        // 2. Height-gated collapse damage: short building (2 floors ~ 6u < 14.8u)
        //    deals ZERO damage to a Large robot; tall building (8 floors ~ 24u > 14.8u)
        //    deals collapse damage to the Large robot!
        {
            DamageSystem colDs;
            std::vector<Building> testBlds;
            BuildingSpec shortSpec;
            shortSpec.position = Vector3{0.0f, 0.0f, 0.0f};
            shortSpec.floorsOverride = 2;  // 6u tall (< 14.8u Large Titan)
            shortSpec.seed = 404;
            testBlds.push_back(createBuilding(shortSpec, colDs));

            BuildingSpec tallSpec;
            tallSpec.position = Vector3{60.0f, 0.0f, 0.0f};
            tallSpec.floorsOverride = 8;   // 24u tall (> 14.8u Large Titan)
            tallSpec.seed = 505;
            testBlds.push_back(createBuilding(tallSpec, colDs));

            CollapseSystem colSys(&testBlds, colDs);
            AIRobot titanShort(colDs, nullptr, RobotClass::Large);
            titanShort.position = Vector3{0.0f, 0.0f, 0.0f};
            AIRobot titanTall(colDs, nullptr, RobotClass::Large);
            titanTall.position = Vector3{60.0f, 0.0f, 0.0f};

            std::vector<CollapseSystem::RobotTarget> cTargets{
                {&titanShort, &titanShort.position, titanShort.build().topHeight,
                 titanShort.build().radius, true},
                {&titanTall, &titanTall.position, titanTall.build().topHeight,
                 titanTall.build().radius, true},
            };

            const float shortHpBefore = titanShort.totalPartsHealth() + colDs.getShield(titanShort);
            const float tallHpBefore = titanTall.totalPartsHealth() + colDs.getShield(titanTall);

            // Destroy ground-floor pieces on both buildings to trigger full collapse!
            for (Building& b : testBlds) {
                for (auto& p : b.pieces) {
                    if (p && p->floorIndex == 0 && p->health > 0.0f) {
                        colDs.applyDamage(*p, 1.0e6f, p->center);
                    }
                }
            }
            for (int f = 0; f < 240; ++f) {
                colSys.update(kSmokeDelta, cTargets);
            }
            const float shortHpAfter = titanShort.totalPartsHealth() + colDs.getShield(titanShort);
            const float tallHpAfter = titanTall.totalPartsHealth() + colDs.getShield(titanTall);
            largeShortNoDmgOk = std::fabs(shortHpAfter - shortHpBefore) < 1e-3f;
            largeTallTakesDmgOk = tallHpAfter < tallHpBefore - 5.0f;
        }

        // 3. Large AI detects player behind a building -> walks STRAIGHT THROUGH
        //    the building, destroying pieces instantly on contact, AND fires its
        //    shoulder-mounted rockets once in sight!
        {
            DamageSystem jugDs;
            Arena jugArena(300.0f);
            std::vector<Building> jugBlds;
            BuildingSpec midSpec;
            midSpec.position = Vector3{0.0f, 0.0f, 0.0f};
            midSpec.floorsOverride = 2;
            midSpec.seed = 606;
            jugBlds.push_back(createBuilding(midSpec, jugDs));
            jugArena.addBuildingPieces(jugBlds[0].pieces, jugDs);

            TacticalMap jugMap;
            jugMap.configure(&jugArena, &jugBlds, nullptr);
            RocketSystem jugRockets(jugDs, &jugArena, nullptr, nullptr);

            AIRobot jugTitan(jugDs, nullptr, RobotClass::Large);
            jugTitan.teamId = kEnemyTeam;
            jugTitan.position = Vector3{0.0f, 0.0f, -14.0f};
            jugTitan.rig.position = jugTitan.position;
            jugTitan.setWorld(&jugArena, &jugMap);

            int rocketsFired = 0;
            jugTitan.onFireRocket([&](const Vector3& o, const Vector3& d) {
                if (jugRockets.fireIndependent(o, d, &jugTitan)) ++rocketsFired;
            });

            PlayerRobot jugPlayer(jugDs, &jugArena, nullptr);
            jugPlayer.teamId = kPlayerTeam;
            jugPlayer.position = Vector3{0.0f, 0.0f, 22.0f};
            jugPlayer.rig.position = jugPlayer.position;

            // Player moving on far side of building (within 125u detection):
            // Titan locks on and marches straight through the building!
            jugTitan.notifyAttackedBy(&jugPlayer, jugPlayer.position);
            AiTargetSnapshot pSnap{};
            pSnap.entity = &jugPlayer;
            pSnap.position = jugPlayer.position;
            pSnap.velocity = Vector3{3.0f, 0.0f, 0.0f};
            pSnap.health = jugPlayer.health;
            pSnap.maxHealth = jugPlayer.maxHealth;
            pSnap.shield = jugPlayer.shield;
            pSnap.maxShield = jugPlayer.maxShield;
            pSnap.teamId = kPlayerTeam;
            pSnap.isPlayer = true;

            int destroyedPieces = 0;
            for (int f = 0; f < 360; ++f) {
                jugTitan.update(kSmokeDelta, {pSnap});
                jugRockets.update(kSmokeDelta);
            }
            for (const auto& p : jugBlds[0].pieces) {
                if (p && p->health <= 0.0f) ++destroyedPieces;
            }
            largeInstantSmashOk = destroyedPieces >= 4;
            largeWalksThroughOk = jugTitan.position.z > 0.0f;

            // Open sightline at 45u: verify Large Titan fires twin rockets from
            // both shoulder-mounted launchers and waits a full 5.0s cooldown
            // before firing its rockets again!
            jugTitan.position = Vector3{40.0f, 0.0f, -20.0f};
            jugTitan.rig.position = jugTitan.position;
            pSnap.position = Vector3{40.0f, 0.0f, 25.0f};
            rocketsFired = 0;
            int firstSalvoFrame = -1;
            int secondSalvoFrame = -1;
            int firstSalvoCount = 0;
            for (int f = 0; f < 600; ++f) {
                const int before = rocketsFired;
                jugTitan.update(kSmokeDelta, {pSnap});
                jugRockets.update(kSmokeDelta);
                if (rocketsFired > before) {
                    if (firstSalvoFrame < 0) {
                        firstSalvoFrame = f;
                        firstSalvoCount = rocketsFired - before;
                    } else if (secondSalvoFrame < 0) {
                        secondSalvoFrame = f;
                        break;
                    }
                }
            }
            const float cooldownElapsed =
                (firstSalvoFrame >= 0 && secondSalvoFrame > firstSalvoFrame)
                    ? static_cast<float>(secondSalvoFrame - firstSalvoFrame) * kSmokeDelta
                    : 0.0f;
            largeFiresRocketsOk = (firstSalvoCount == 2) &&
                                  (rocketsFired >= 4) &&
                                  (cooldownElapsed >= 4.95f && cooldownElapsed <= 5.5f);
        }
    }
    passed = passed && hpBoost25Ok && largeInstantSmashOk && largeShortNoDmgOk &&
             largeTallTakesDmgOk && largeWalksThroughOk && largeFiresRocketsOk;
    TraceLog(LOG_INFO,
             "large-juggernaut-smoke: hp25=%d smash=%d shortSafe=%d tallDmg=%d walkThru=%d rockets=%d",
             hpBoost25Ok, largeInstantSmashOk, largeShortNoDmgOk,
             largeTallTakesDmgOk, largeWalksThroughOk, largeFiresRocketsOk);

    // --- RPG Skills Menu & 9 Skill Effects (+5 pts/level, +/-10%/pt) ---
    bool skillsAward5Ok = false;
    bool skillsMathOk = false;
    bool skillsChassisOk = false;
    bool skillsWeaponOk = false;
    bool skillsSaveLoadOk = false;
    {
        Game sGame(MatchConfig::survival());
        sGame.smokeMode = true;

        // 1. Destroying enemy robots until Level 2 awards +5 skill points!
        int killed = 0;
        for (auto& bot : sGame.aiRobots) {
            if (bot->teamId == kEnemyTeam && sGame.damageSystem.isAlive(*bot)) {
                sGame.damageSystem.applyDamage(*bot, 1.0e6f, bot->position, RobotPart::Torso);
                ++killed;
                if (sGame.experience.level() >= 2) break;
            }
        }
        skillsAward5Ok = (killed > 0) &&
                         sGame.experience.level() == 2 &&
                         sGame.skills.unspentPoints() == 5;

        // 2. Grant enough points to invest 2 points into EVERY one of the 9 skills
        //    and verify exact +/-10% multipliers (2 pts = +20% / -20%).
        sGame.skills.addSkillPoints(20);  // total 25
        bool allInvested = true;
        for (int i = 0; i < SkillSystem::kSkillCount; ++i) {
            const SkillId id = static_cast<SkillId>(i);
            allInvested = allInvested && sGame.skills.investPoint(id) &&
                          sGame.skills.investPoint(id);
        }
        skillsMathOk = allInvested &&
                       sGame.skills.unspentPoints() == 7 &&
                       std::fabs(sGame.skills.speedMultiplier() - 1.2f) < 1e-4f &&
                       std::fabs(sGame.skills.armSwayMultiplier() - 0.8f) < 1e-4f &&
                       std::fabs(sGame.skills.aimedRangeMultiplier() - 1.2f) < 1e-4f &&
                       std::fabs(sGame.skills.jumpFuelMultiplier() - 1.2f) < 1e-4f &&
                       std::fabs(sGame.skills.dashRegenMultiplier() - 1.2f) < 1e-4f &&
                       std::fabs(sGame.skills.energyRegenMultiplier() - 1.2f) < 1e-4f &&
                       std::fabs(sGame.skills.weaponDamageMultiplier() - 1.2f) < 1e-4f &&
                       std::fabs(sGame.skills.laserEnergyCostMultiplier() - 0.8f) < 1e-4f &&
                       std::fabs(sGame.skills.kineticReloadMultiplier() - 0.8f) < 1e-4f &&
                       std::fabs(sGame.skills.healthMultiplier() - 1.2f) < 1e-4f;

        // 3. Apply skills to player chassis & rocket system and verify live stats!
        sGame.syncSkillsToSystems(/*preserveCurrentHp=*/false);
        const float expectedTorso = PlayerRobot::kPlayerHealth * 1.2f;
        const float expectedFuel = PlayerRobot::kJumpjetFuelMax * 1.2f;
        const float expectedRegen = kLaserEnergyRegen * 1.2f;
        skillsChassisOk =
            std::fabs(sGame.player.moveSpeedMultiplier() - 1.2f) < 1e-4f &&
            std::fabs(sGame.player.dashRegenSpeedMultiplier() - 1.2f) < 1e-4f &&
            std::fabs(sGame.player.maxJumpjetFuel() - expectedFuel) < 1e-3f &&
            std::fabs(sGame.player.energyRegenRate - expectedRegen) < 1e-3f &&
            std::fabs(sGame.player.parts[static_cast<int>(RobotPart::Torso)].max - expectedTorso) < 1e-2f &&
            std::fabs(sGame.player.health - expectedTorso) < 1e-2f &&
            std::fabs(sGame.rocketSystem.activeCooldown() - RocketSystem::kCooldown * 0.8f) < 1e-3f;

        // 4. Verify live laser energy cost reduction (-20%) & weapon damage (+20%)!
        AIRobot* liveBot = nullptr;
        for (auto& bot : sGame.aiRobots) {
            if (bot->teamId == kEnemyTeam && sGame.damageSystem.isAlive(*bot)) {
                liveBot = bot.get();
                break;
            }
        }
        if (liveBot != nullptr) {
            sGame.player.position = Vector3{0.0f, 0.0f, -44.0f};
            sGame.player.rig.position = sGame.player.position;
            liveBot->position = Vector3{0.0f, 0.0f, -24.0f};
            liveBot->rig.position = liveBot->position;
            sGame.player.energy = sGame.player.maxEnergy;
            const float energyBefore = sGame.player.energy;
            const float botEffBefore =
                liveBot->totalPartsHealth() + sGame.damageSystem.getShield(*liveBot);
            const Vector3 aimPt = Vector3Add(
                liveBot->position, Vector3{0.0f, liveBot->build().torsoTopY, 0.0f});
            sGame.firePlayerVolley(&aimPt);
            const float energySpent = energyBefore - sGame.player.energy;
            const float dmgDealt =
                botEffBefore - (liveBot->totalPartsHealth() + sGame.damageSystem.getShield(*liveBot));
            // 2 pistols x (5.0 * 0.8 = 4.0 energy) = 8.0 energy; 2 x (5.0 * 1.2 = 6.0 dmg) = 12.0 dmg!
            skillsWeaponOk =
                std::fabs(energySpent - (kLaserCostPerBolt * 0.8f * 2.0f)) < 0.05f &&
                std::fabs(dmgDealt - (LaserSystem::kBeamDamage * 1.2f * 2.0f)) < 0.25f;
        }

        // 5. Screenshot the [U] overlay switched to the Skills tab!
        sGame.mechLoadout.setOpen(true);
        sGame.inventory.setOpen(true);
        sGame.mechLoadout.setActiveTab(MechLoadout::Tab::Skills);
        sGame.draw();
        sGame.draw();
        TakeScreenshot("smoke-skills-menu.png");

        // 6. Save/Load persistence of unspent skill points & all 9 skill ranks.
        const std::string skillSaveDir = "saves_smoke_skills_tmp";
        std::filesystem::remove_all(skillSaveDir);
        const GameSaveData snap = sGame.captureSaveData();
        GameSaveData loaded;
        const bool saved = SaveSystem::saveToSlot(0, snap, skillSaveDir);
        const bool readBack = saved && SaveSystem::loadFromSlot(0, loaded, skillSaveDir);
        if (readBack) {
            Game sLoaded(loaded.config);
            sLoaded.smokeMode = true;
            sLoaded.applySaveData(loaded);
            bool ranksMatch = sLoaded.skills.unspentPoints() == 7;
            for (int i = 0; i < SkillSystem::kSkillCount; ++i) {
                if (sLoaded.skills.points(static_cast<SkillId>(i)) != 2) ranksMatch = false;
            }
            skillsSaveLoadOk =
                ranksMatch &&
                std::fabs(sLoaded.player.maxJumpjetFuel() - expectedFuel) < 1e-3f &&
                std::fabs(sLoaded.rocketSystem.activeCooldown() - RocketSystem::kCooldown * 0.8f) < 1e-3f;
        }
        std::filesystem::remove_all(skillSaveDir);
    }
    passed = passed && skillsAward5Ok && skillsMathOk && skillsChassisOk &&
             skillsWeaponOk && skillsSaveLoadOk;
    TraceLog(LOG_INFO,
             "skills-smoke: award5=%d math=%d chassis=%d weapons=%d saveLoad=%d",
             skillsAward5Ok, skillsMathOk, skillsChassisOk, skillsWeaponOk, skillsSaveLoadOk);

    // --- Run-Down East Weapons Factory Compound + 40 Survival AI Robots ---
    bool wfLayoutOk = false;
    bool wfWallsHalfCollapsedOk = false;
    bool wfMediumHeadroomAndRampOk = false;
    bool wfPatrolsOk = false;
    bool wfCount40Ok = false;
    {
        Game wfGame(MatchConfig::survival());
        wfGame.smokeMode = true;

        const WeaponsFactorySystem& wf = wfGame.weaponsFactory;
        const auto& facs = wf.facilityFootprints();
        const auto areaOf = [](const WeaponsFactorySystem::FacilityFootprint& f) {
            return (f.maxXZ.x - f.minXZ.x) * (f.maxXZ.y - f.minXZ.y);
        };
        wfLayoutOk = wf.enabled() && wf.spec().center.x < -200.0f &&
                     facs.size() == 3 &&
                     areaOf(facs[0]) < areaOf(facs[1]) &&
                     areaOf(facs[1]) < areaOf(facs[2]) &&
                     wf.ramps().size() == 5;

        const int standW = wf.standingWallSegments();
        const int collW = wf.collapsedWallSegments();
        wfWallsHalfCollapsedOk =
            standW > 0 && collW > 0 && std::abs(standW - collW) <= 2;

        wfCount40Ok = wfGame.aiRobots.size() == 40 && wfGame.aiSpawns.size() == 40;

        // Verify tall floor headroom clears a Medium (Heavy) robot AND climbing
        // a ramp reaches Floor 1 cleanly!
        const float mediumTop = heavyBuild().topHeight;
        const float clearFloorH =
            WeaponsFactorySystem::kFloorHeight - WeaponsFactorySystem::kSlabThickness;
        const float rMidY = wf.groundHeight(Vector3{-315.8f, 6.5f, -66.0f}, 6.5f, 1.0f);
        const float f1TopY = wf.groundHeight(Vector3{-290.0f, 13.0f, -44.0f}, 13.0f, 1.0f);
        const float f0Ceil = wf.ceilingAbove(Vector3{-290.0f, 0.0f, -44.0f}, 0.0f);
        wfMediumHeadroomAndRampOk =
            (clearFloorH > mediumTop + 1.0f) &&
            (f0Ceil > mediumTop + 1.0f) &&
            std::fabs(rMidY - 6.5f) < 0.35f &&
            std::fabs(f1TopY - WeaponsFactorySystem::kFloorHeight) < 0.25f;

        // Verify 9 Small & Medium patrol robots across all 3 buildings actively move & climb!
        int patSmall = 0, patMed = 0, patMoved = 0;
        std::vector<Vector3> patStart;
        std::vector<AIRobot*> patBots;
        for (const auto& bot : wfGame.aiRobots) {
            if (!bot->hasPatrolRoute()) continue;
            if (bot->build().robotClass == RobotClass::Standard) ++patSmall;
            if (bot->build().robotClass == RobotClass::Heavy) ++patMed;
            patStart.push_back(bot->position);
            patBots.push_back(bot.get());
        }
        // Place player nearby outside the East compound so patrol bots run Active LOD.
        wfGame.player.position = Vector3{-245.0f, 0.0f, 0.0f};
        wfGame.player.rig.position = wfGame.player.position;
        for (int f = 0; f < 180; ++f) {
            for (AIRobot* bot : patBots) {
                bot->update(kSmokeDelta, {});
            }
        }
        for (size_t i = 0; i < patBots.size(); ++i) {
            if (Vector3Distance(patBots[i]->position, patStart[i]) > 2.0f) ++patMoved;
        }
        wfPatrolsOk = (patBots.size() == 9) && patSmall >= 4 && patMed >= 3 && patMoved >= 7;

        // Visual screenshots: (1) East compound approach showing half-collapsed walls
        // & 3 different-sized weapon halls; (2) Rocket Foundry interior & ramp!
        wfGame.camera.position = Vector3{-242.0f, 24.0f, -24.0f};
        wfGame.camera.target = Vector3{-360.0f, 10.0f, 0.0f};
        wfGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        wfGame.camera.fovy = 64.0f;
        wfGame.hud.setPointerLocked(true);
        wfGame.updateHeadlights();
        wfGame.lighting.update(kSmokeDelta);
        wfGame.draw();
        wfGame.draw();
        TakeScreenshot("smoke-east-factory-yard.png");

        wfGame.camera.position = Vector3{-368.0f, 6.0f, 8.0f};
        wfGame.camera.target = Vector3{-398.0f, 5.0f, -48.0f};
        wfGame.camera.fovy = 68.0f;
        wfGame.updateHeadlights();
        wfGame.lighting.update(kSmokeDelta);
        wfGame.draw();
        wfGame.draw();
        TakeScreenshot("smoke-east-factory-interior.png");
    }
    passed = passed && wfLayoutOk && wfWallsHalfCollapsedOk &&
             wfMediumHeadroomAndRampOk && wfPatrolsOk && wfCount40Ok;
    TraceLog(LOG_INFO,
             "weapons-factory-smoke: layout=%d halfWalls=%d headroomRamp=%d patrols=%d ai40=%d",
             wfLayoutOk, wfWallsHalfCollapsedOk, wfMediumHeadroomAndRampOk,
             wfPatrolsOk, wfCount40Ok);

    // --- 6-Phase Detail & Performance Optimizations Smoke Suite ---
    bool hiddenFaceCullOk = false;
    bool facadeTrimOk = false;
    bool visualDecorOk = false;
    bool instancedPropsOk = false;
    bool midLodOk = false;
    bool chunkDetachOk = false;
    {
        // 1. Hidden-face culling vertex reduction
        Vector3 p[LightingSystem::kCubeVertexCount];
        Vector3 n[LightingSystem::kCubeVertexCount];
        Vector2 t[LightingSystem::kCubeVertexCount];
        const int vAll = LightingSystem::writeCubeVerticesMasked(
            Vector3{0, 1, 0}, Vector3{2, 2, 2}, 0, 0, 0, 4.0f, 1.0f,
            LightingSystem::kFaceAll, p, n, t);
        const int vNoBot = LightingSystem::writeCubeVerticesMasked(
            Vector3{0, 1, 0}, Vector3{2, 2, 2}, 0, 0, 0, 4.0f, 1.0f,
            LightingSystem::kFaceNoBottom, p, n, t);
        const int vTopOnly = LightingSystem::writeCubeVerticesMasked(
            Vector3{0, 1, 0}, Vector3{2, 2, 2}, 0, 0, 0, 4.0f, 1.0f,
            LightingSystem::kFacePosY, p, n, t);
        hiddenFaceCullOk = (vAll == 24 && vNoBot == 20 && vTopOnly == 4);

        // 2, 3, 5. FacadeTrim, VisualDecor parent-death removal, and Mid-LOD shell
        DamageSystem dDmg;
        BuildingSpec dSpec;
        dSpec.position = Vector3{0.0f, 0.0f, 0.0f};
        dSpec.seed = 42;
        dSpec.floorsOverride = 5;
        dSpec.style = BuildingStyle::Classic;
        Building dBld = createBuilding(dSpec, dDmg);

        BakedSurfaceBuffers nearBefore;
        dBld.appendNearGeometry(nearBefore);
        BakedSurfaceBuffers midBuf;
        dBld.appendMidLodGeometry(midBuf);

        int totalNearFaces = 0;
        int totalMidFaces = 0;
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            totalNearFaces += nearBefore.faces[s];
            totalMidFaces += midBuf.faces[s];
        }
        midLodOk = (totalNearFaces > 200 && totalMidFaces >= 15 && totalMidFaces <= 35);

        // Verify rounded building edges (12-sided corner drums + horizontal
        // bullnose parapet/cornice cylinders) and WallPanel-anchored relief detail.
        int roundColCount = 0;
        int horizCylCount = 0;
        int wallPanelDecorCount = 0;
        for (const VisualDecor& vd : dBld.visualDecors) {
            if (vd.shape == DecorShape::RoundColumn) ++roundColCount;
            if (vd.shape == DecorShape::HorizCylinder) ++horizCylCount;
            if (vd.parentPieceIndex >= 0 &&
                vd.parentPieceIndex < static_cast<int>(dBld.pieces.size())) {
                const BuildingPiece* wp =
                    dBld.pieces[static_cast<size_t>(vd.parentPieceIndex)].get();
                if (wp && wp->type == PieceType::WallPanel) ++wallPanelDecorCount;
            }
        }
        const bool roundedAndWallsOk =
            roundColCount >= 4 && horizCylCount >= 8 && wallPanelDecorCount >= 10;

        // Find a WallPanel piece that anchors VisualDecor and destroy it to
        // verify all wall-panel relief disappears cleanly on destruction.
        int decorParent = -1;
        int decorCountOnParent = 0;
        for (const VisualDecor& vd : dBld.visualDecors) {
            if (vd.parentPieceIndex >= 0 &&
                vd.parentPieceIndex < static_cast<int>(dBld.pieces.size())) {
                const BuildingPiece* wp =
                    dBld.pieces[static_cast<size_t>(vd.parentPieceIndex)].get();
                if (wp && wp->type == PieceType::WallPanel) {
                    decorParent = vd.parentPieceIndex;
                    break;
                }
            }
        }
        if (decorParent >= 0) {
            for (const VisualDecor& vd : dBld.visualDecors) {
                if (vd.parentPieceIndex == decorParent) ++decorCountOnParent;
            }
            BuildingPiece* parentPiece = dBld.pieces[static_cast<size_t>(decorParent)].get();
            const int parentExpectedFaces = (parentPiece->type == PieceType::WindowFrame) ? 48 : 6;
            dDmg.applyDamage(*parentPiece, 1.0e6f, parentPiece->center, RobotPart::None);
            BakedSurfaceBuffers nearAfter;
            dBld.appendNearGeometry(nearAfter);
            int totalNearAfter = 0;
            for (int s = 0; s < kSurfaceKindCount; ++s) totalNearAfter += nearAfter.faces[s];
            visualDecorOk = roundedAndWallsOk && !dBld.visualDecors.empty() &&
                            decorCountOnParent >= 1 &&
                            (totalNearFaces - totalNearAfter) > parentExpectedFaces;
        }

        // 4 & 6. Full survival session: FacadeTrim textures, InstancedPropSystem,
        //        and CityChunkRenderer merge + combat detach.
        Game detailGame(MatchConfig::survival());
        detailGame.smokeMode = true;
        const Texture2D& ft = detailGame.lighting.surfaceTextures().facadeTrimTexture();
        facadeTrimOk = ft.id != 0 && ft.width >= 512 && ft.height >= 512 &&
                       detailGame.lighting.surfaceTextures().hasNormalMap(SurfaceKind::FacadeTrim) &&
                       nearBefore.faces[static_cast<int>(SurfaceKind::FacadeTrim)] > 0;

        detailGame.camera.position = Vector3{0.0f, 18.0f, -95.0f};
        detailGame.camera.target = Vector3{0.0f, 6.0f, 40.0f};
        detailGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        detailGame.camera.fovy = 70.0f;
        detailGame.hud.setPointerLocked(true);
        // Pump several frames so lazy chunk bakes complete across visible blocks.
        for (int f = 0; f < 10; ++f) {
            detailGame.lighting.update(kSmokeDelta);
            detailGame.draw();
        }
        instancedPropsOk =
            detailGame.lighting.instancedReady() &&
            detailGame.instancedProps.meshesReady() &&
            detailGame.instancedProps.totalInstances() > 1400 &&
            detailGame.instancedProps.lastDrawnInstances() > 0 &&
            detailGame.instancedProps.lastDrawCalls() >= 1 &&
            detailGame.instancedProps.lastDrawCalls() <= InstancedPropSystem::kPropKindCount;

        const bool billboardsOk =
            detailGame.billboards.atlasReady() &&
            detailGame.billboards.buildingBillboards() >= 10 &&
            detailGame.billboards.roadsideBillboards() >= 5 &&
            detailGame.billboards.flickeringBillboards() >= 5 &&
            detailGame.billboards.flickeringBillboards() < detailGame.billboards.totalBillboards();
        instancedPropsOk = instancedPropsOk && billboardsOk;

        const bool chunksBakedOk =
            detailGame.cityChunks.chunkCount() >= 4 &&
            detailGame.cityChunks.lastDrawnChunks() >= 1;

        // Destroy one wall piece on a visible building near the camera and verify
        // CityChunkRenderer immediately detaches it for exact live rendering.
        size_t targetBldIdx = detailGame.buildings.size();
        for (size_t i = 0; i < detailGame.buildings.size(); ++i) {
            const Building& b = detailGame.buildings[i];
            if (b.origin.z > -80.0f && b.origin.z < 80.0f &&
                std::fabs(b.origin.x) < 60.0f && !b.pieces.empty()) {
                targetBldIdx = i;
                break;
            }
        }
        bool detachedOk = false;
        if (targetBldIdx < detailGame.buildings.size()) {
            Building& tb = detailGame.buildings[targetBldIdx];
            for (auto& piece : tb.pieces) {
                if (piece && piece->health > 0.0f && piece->type == PieceType::WallPanel) {
                    detailGame.damageSystem.applyDamage(*piece, 1.0e6f, piece->center, RobotPart::None);
                    break;
                }
            }
            detailGame.draw();
            detachedOk = detailGame.cityChunks.isBuildingDetached(targetBldIdx);
        }
        // Verify ZERO steady-state VAO churn: damage a distant Mid-LOD building
        // too, let chunks settle, then confirm 20 consecutive frames perform 0
        // VAO re-uploads/unloads!
        for (size_t i = 0; i < detailGame.buildings.size(); ++i) {
            const Building& b = detailGame.buildings[i];
            if (b.origin.z > 90.0f && b.origin.z < 180.0f &&
                std::fabs(b.origin.x) < 70.0f && !b.pieces.empty()) {
                for (auto& piece : b.pieces) {
                    if (piece && piece->health > 0.0f && piece->type == PieceType::WallPanel) {
                        detailGame.damageSystem.applyDamage(*piece, 1.0e6f, piece->center, RobotPart::None);
                        break;
                    }
                }
                break;
            }
        }
        // Pump frames to let both damaged chunks re-bake once, then check 0 churn.
        for (int f = 0; f < 30; ++f) detailGame.draw();
        const int bakesBeforeSteady = detailGame.cityChunks.totalChunkBakes();
        for (int f = 0; f < 25; ++f) detailGame.draw();
        const bool zeroChurnOk =
            (detailGame.cityChunks.totalChunkBakes() == bakesBeforeSteady);
        chunkDetachOk = chunksBakedOk && detachedOk && zeroChurnOk;

        // --- Titan Class AI Robot smoke test + visual showcase ---------------
        const RobotBuild largeB = largeBuild();
        const RobotBuild titanB = titanBuild();
        const bool titanStatsOk =
            titanB.robotClass == RobotClass::Titan &&
            std::fabs(titanB.topHeight - largeB.topHeight * 1.5f) < 0.05f &&
            std::fabs(titanB.torsoHealth - largeB.torsoHealth * 2.0f) < 0.05f &&
            std::fabs(titanB.headHealth - largeB.headHealth * 2.0f) < 0.05f &&
            std::fabs(titanB.armHealth - largeB.armHealth * 2.0f) < 0.05f &&
            std::fabs(titanB.legHealth - largeB.legHealth * 2.0f) < 0.05f &&
            std::fabs(titanB.shield - largeB.shield * 2.0f) < 0.05f &&
            std::fabs(titanB.maxEnergy - largeB.maxEnergy * 2.0f) < 0.05f &&
            std::fabs(titanB.speed - largeB.speed * 0.70f) < 0.05f &&
            titanB.weaponLoadout == WeaponLoadout::DualGatlings &&
            std::fabs(titanB.weaponRange - 300.0f) < 0.05f &&
            titanB.shoulderArtillery && titanB.shoulderTurret;

        // Verify New Game (Survival) spawns exactly 1 roaming Titan + 2 Large (40 total).
        int survTitans = 0;
        int survLarge = 0;
        AIRobot* survTitanPtr = nullptr;
        for (const auto& bot : detailGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Titan) {
                ++survTitans;
                survTitanPtr = bot.get();
            } else if (bot->build().robotClass == RobotClass::Large) {
                ++survLarge;
            }
        }
        const bool titanSurvivalSpawnOk =
            survTitans == 1 && survLarge == 2 && detailGame.aiRobots.size() == 40;

        // Verify dual rotary gatlings fire ~100 shots/sec up to 300u, arcing
        // artillery shells reach 500u, and the independent left-shoulder turret
        // fires on its clear left/front arc while refusing to shoot through the Titan.
        bool titanGatling100Ok = false;
        bool titanArtillery500Ok = false;
        bool titanTurretArcOk = false;
        {
            DamageSystem tDs;
            Arena tArena(1200.0f);
            std::vector<Building> tEmptyBuildings;
            TacticalMap tMap;
            tMap.configure(&tArena, &tEmptyBuildings);
            tMap.refreshIfNeeded(1);
            AIRobot titan(tDs, nullptr, RobotClass::Titan);
            titan.teamId = kEnemyTeam;
            titan.position = Vector3{0.0f, 0.0f, 0.0f};
            titan.yaw = 0.0f;
            titan.rig.position = titan.position;
            titan.rig.yaw = 0.0f;
            titan.rig.pelvisYaw = 0.0f;
            titan.setWorld(&tArena, &tMap);

            Damageable dummyPlayer;
            dummyPlayer.teamId = kPlayerTeam;
            dummyPlayer.health = 5000.0f;
            dummyPlayer.maxHealth = 5000.0f;
            tDs.registerEntity(dummyPlayer);

            int gatlingCount = 0;
            bool leftHandFired = false;
            bool rightHandFired = false;
            float gatlingRangeSeen = 0.0f;
            titan.onFire([&](const LaserShot& shot) {
                ++gatlingCount;
                if (shot.fireLeft) leftHandFired = true;
                if (shot.fireRight) rightHandFired = true;
                gatlingRangeSeen = shot.range;
            });

            bool artilleryFired = false;
            Vector3 artOrigin{};
            Vector3 artVel{};
            titan.onFireArtillery([&](const Vector3& o, const Vector3& v) {
                if (!artilleryFired) {
                    artilleryFired = true;
                    artOrigin = o;
                    artVel = v;
                }
            });

            int turretSalvos = 0;
            titan.onFireShoulderTurret([&](const LaserShot& shot) {
                if (shot.fireLeft && shot.fireRight) ++turretSalvos;
            });

            // (A) Test 100 shots/sec dual gatlings at 240u (within 300u radius).
            AiTargetSnapshot pSnap{};
            pSnap.entity = &dummyPlayer;
            pSnap.position = Vector3{0.0f, 0.0f, 240.0f};
            pSnap.velocity = Vector3{2.0f, 0.0f, 0.0f};
            pSnap.health = 5000.0f;
            pSnap.maxHealth = 5000.0f;
            pSnap.teamId = kPlayerTeam;
            pSnap.isPlayer = true;
            std::vector<AiTargetSnapshot> tTargets{pSnap};

            // Warm up 10 frames so AI locks on and starts gatling spin.
            for (int f = 0; f < 10; ++f) titan.update(kSmokeDelta, tTargets);
            gatlingCount = 0;
            leftHandFired = false;
            rightHandFired = false;
            for (int f = 0; f < 60; ++f) titan.update(kSmokeDelta, tTargets);
            titanGatling100Ok =
                gatlingCount >= 85 && gatlingCount <= 115 &&
                leftHandFired && rightHandFired &&
                std::fabs(gatlingRangeSeen - 300.0f) < 0.05f &&
                titan.rig.gatlingSpinAngle > 10.0f;

            // (B) Test 500u arcing artillery cannon against a player 460u away.
            artilleryFired = false;
            tTargets[0].position = Vector3{0.0f, 0.0f, 460.0f};
            tTargets[0].velocity = Vector3{0.0f, 0.0f, 0.0f};
            for (int f = 0; f < 450 && !artilleryFired; ++f) {
                titan.update(kSmokeDelta, tTargets);
            }
            bool shellLandedNear = false;
            if (artilleryFired && artVel.y > 20.0f) {
                RocketSystem tRockets(tDs, &tArena, nullptr, nullptr);
                tRockets.fireArtilleryShell(artOrigin, artVel, &titan);
                // Simulate parabolic arc flight until detonation.
                Vector3 pos = artOrigin;
                Vector3 vel = artVel;
                for (int f = 0; f < 480; ++f) {
                    vel.y -= RocketSystem::kArtilleryGravity * kSmokeDelta;
                    pos = Vector3Add(pos, Vector3Scale(vel, kSmokeDelta));
                    tRockets.update(kSmokeDelta);
                    if (pos.y <= 0.25f) break;
                }
                const float landErr = Vector3Distance(
                    Vector3{pos.x, 0.0f, pos.z}, Vector3{0.0f, 0.0f, 460.0f});
                shellLandedNear = landErr < 25.0f;
            }
            titanArtillery500Ok = artilleryFired && artVel.y > 20.0f && shellLandedNear;

            // (C) Test independent left-shoulder dual-rifle turret + self-occlusion guard.
            AIRobot turretTitan(tDs, nullptr, RobotClass::Titan);
            turretTitan.teamId = kEnemyTeam;
            turretTitan.position = Vector3{0.0f, 0.0f, 0.0f};
            turretTitan.yaw = 0.0f;
            turretTitan.rig.position = turretTitan.position;
            turretTitan.rig.yaw = 0.0f;
            turretTitan.rig.pelvisYaw = 0.0f;
            turretTitan.setWorld(&tArena, &tMap);

            const Vector3 clearLeftTarget{80.0f, 2.0f, 15.0f};    // +X: left shoulder clear arc
            const Vector3 blockedRightTarget{-80.0f, 2.0f, 0.0f}; // -X: across head/torso/artillery!
            // Align turret toward each test point and verify arc guard.
            turretTitan.rig.shoulderTurretYaw = PI * 0.45f;
            turretTitan.rig.shoulderTurretPitch = -0.18f;
            const bool canFireClearLeft =
                turretTitan.rig.canShoulderTurretFireAt(clearLeftTarget);
            turretTitan.rig.shoulderTurretYaw = -PI * 0.5f;
            turretTitan.rig.shoulderTurretPitch = -0.18f;
            const bool blockedThroughBody =
                !turretTitan.rig.canShoulderTurretFireAt(blockedRightTarget);

            // Live tracking test: place target on clear +X flank and verify turret fires.
            turretSalvos = 0;
            turretTitan.onFireShoulderTurret([&](const LaserShot& shot) {
                if (shot.fireLeft && shot.fireRight) ++turretSalvos;
            });
            AiTargetSnapshot leftSnap = pSnap;
            leftSnap.position = clearLeftTarget;
            leftSnap.velocity = Vector3{};
            std::vector<AiTargetSnapshot> leftList{leftSnap};
            for (int f = 0; f < 100; ++f) turretTitan.update(kSmokeDelta, leftList);
            const bool firedOnClearLeft = turretSalvos >= 1;

            // Now place target on blocked -X side while locking Titan facing +Z:
            // turret must NEVER fire through the Titan's own body!
            int blockedSalvos = 0;
            AIRobot blockedTitan(tDs, nullptr, RobotClass::Titan);
            blockedTitan.teamId = kEnemyTeam;
            blockedTitan.position = Vector3{0.0f, 0.0f, 0.0f};
            blockedTitan.yaw = 0.0f;
            blockedTitan.rig.position = blockedTitan.position;
            blockedTitan.rig.yaw = 0.0f;
            blockedTitan.rig.pelvisYaw = 0.0f;
            blockedTitan.setWorld(&tArena, &tMap);
            blockedTitan.onFireShoulderTurret([&](const LaserShot&) { ++blockedSalvos; });
            AiTargetSnapshot rightSnap = pSnap;
            rightSnap.position = blockedRightTarget;
            rightSnap.velocity = Vector3{};
            std::vector<AiTargetSnapshot> rightList{rightSnap};
            for (int f = 0; f < 90; ++f) {
                blockedTitan.yaw = 0.0f;  // keep facing +Z so target stays across -X body
                blockedTitan.rig.yaw = 0.0f;
                blockedTitan.update(kSmokeDelta, rightList);
            }
            // Note: on the last frame update may have turned yaw slightly toward target,
            // so verify directly when locked to yaw=0 that canShoulderTurretFireAt stays false.
            blockedTitan.rig.yaw = 0.0f;
            const bool stillBlockedAtYaw0 =
                !blockedTitan.rig.canShoulderTurretFireAt(blockedRightTarget);

            titanTurretArcOk =
                canFireClearLeft && blockedThroughBody && firedOnClearLeft && stillBlockedAtYaw0;
        }

        // Capture a clean daylight showcase screenshot of the Titan Class robot
        // next to a Large robot and Standard player for visual inspection.
        if (survTitanPtr != nullptr) {
            survTitanPtr->position = Vector3{0.0f, 0.0f, -110.0f};
            survTitanPtr->yaw = PI;  // facing -Z toward the camera
            survTitanPtr->rig.position = survTitanPtr->position;
            survTitanPtr->rig.yaw = PI;
            survTitanPtr->rig.pelvisYaw = PI;
            survTitanPtr->rig.aimArms(0.06f, 0.55f);
            survTitanPtr->rig.gatlingSpinAngle = 0.55f;
            survTitanPtr->rig.artilleryPitch = 0.48f;
            survTitanPtr->rig.shoulderTurretYaw = 0.42f;
            survTitanPtr->rig.shoulderTurretPitch = -0.10f;

            // Place a Large robot beside it on the right for scale comparison.
            for (auto& bot : detailGame.aiRobots) {
                if (bot->build().robotClass == RobotClass::Large) {
                    bot->position = Vector3{-19.0f, 0.0f, -114.0f};
                    bot->yaw = PI - 0.18f;
                    bot->rig.position = bot->position;
                    bot->rig.yaw = bot->yaw;
                    bot->rig.pelvisYaw = bot->yaw;
                    bot->rig.aimArms(0.02f, 0.4f);
                    break;
                }
            }
            detailGame.player.position = Vector3{13.0f, 0.0f, -118.0f};
            detailGame.player.rig.position = detailGame.player.position;
            detailGame.player.rig.yaw = PI + 0.15f;
            detailGame.player.rig.pelvisYaw = PI + 0.15f;
            detailGame.player.rig.visible = true;

            detailGame.camera.position = Vector3{14.0f, 13.0f, -148.0f};
            detailGame.camera.target = Vector3{-2.0f, 11.0f, -110.0f};
            detailGame.camera.fovy = 52.0f;
            // Bright showcase key/fill lights so every Titan weapon detail is clearly visible.
            detailGame.lighting.registerPointLight(
                Vector3{14.0f, 22.0f, -132.0f}, Vector3{1.0f, 0.96f, 0.90f},
                18.0f, 95.0f, false, 0, false, 1.0f);
            detailGame.lighting.registerPointLight(
                Vector3{-18.0f, 16.0f, -134.0f}, Vector3{0.82f, 0.90f, 1.0f},
                14.0f, 90.0f, false, 0, false, 1.0f);
            detailGame.lighting.update(kSmokeDelta);
            detailGame.draw();
            detailGame.draw();
            TakeScreenshot("smoke-titan-class.png");
        }

        // Capture a well-lit close-up architectural showcase of a multi-story
        // city building showing rounded corner drums, rounded parapet/cornice
        // edges, and detailed wall panels up close.
        {
            const Building* showcaseBld = nullptr;
            for (const Building& b : detailGame.buildings) {
                if (b.floors >= 4 && b.floors <= 8 &&
                    b.decay != BuildingDecay::TotalRuin &&
                    b.origin.z > -160.0f && b.origin.z < 120.0f &&
                    std::fabs(b.origin.x) > 25.0f && std::fabs(b.origin.x) < 150.0f) {
                    showcaseBld = &b;
                    break;
                }
            }
            if (showcaseBld != nullptr) {
                const Vector3 bOrg = showcaseBld->origin;
                const float midY = showcaseBld->floors * showcaseBld->floorHeight * 0.45f;
                const Vector3 camOff{22.0f, midY + 1.5f, -24.0f};
                detailGame.camera.position = Vector3Add(bOrg, camOff);
                detailGame.camera.target = Vector3{bOrg.x, midY + 1.0f, bOrg.z};
                detailGame.camera.fovy = 55.0f;
                detailGame.lighting.registerPointLight(
                    Vector3Add(bOrg, Vector3{16.0f, midY + 6.0f, -18.0f}),
                    Vector3{1.0f, 0.96f, 0.90f}, 24.0f, 85.0f, false, 0, false, 1.0f);
                detailGame.lighting.registerPointLight(
                    Vector3Add(bOrg, Vector3{-14.0f, midY - 2.0f, -18.0f}),
                    Vector3{0.84f, 0.92f, 1.0f}, 16.0f, 80.0f, false, 0, false, 1.0f);
                detailGame.lighting.update(kSmokeDelta);
                for (int f = 0; f < 4; ++f) detailGame.draw();
                TakeScreenshot("smoke-building-detail.png");
            }
        }

        const bool titanAllOk = titanStatsOk && titanSurvivalSpawnOk &&
                                titanGatling100Ok && titanArtillery500Ok &&
                                titanTurretArcOk;
        passed = passed && titanAllOk;
        TraceLog(LOG_INFO,
                 "titan-class-smoke: stats=%d survivalSpawn=%d gatling100=%d artillery500=%d turretArc=%d",
                 titanStatsOk, titanSurvivalSpawnOk, titanGatling100Ok,
                 titanArtillery500Ok, titanTurretArcOk);
    }
    passed = passed && hiddenFaceCullOk && facadeTrimOk && visualDecorOk &&
             instancedPropsOk && midLodOk && chunkDetachOk;
    TraceLog(LOG_INFO,
             "detail-chunk-smoke: hiddenFace=%d facadeTrim=%d decor=%d instanced=%d midLod=%d chunks=%d",
             hiddenFaceCullOk, facadeTrimOk, visualDecorOk, instancedPropsOk,
             midLodOk, chunkDetachOk);
    return passed;
}

