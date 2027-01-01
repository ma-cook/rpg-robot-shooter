#include <cstdio>

#include "tests/SmokeTests.hpp"
#include "game/GameSession.hpp"
#include "ui/IntroCutscene.hpp"
#include "ui/MechSelectMenu.hpp"
#include "ui/SkirmishMenu.hpp"

bool runCombatSmokeTests() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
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
        // Direct bot takes 30 (kRobotShield -> -30); the splash bot inside 7
        // units of the impact takes 10 (-> -10); the bot 15 units out is untouched.
        rocketDirectSplash =
            rockets.explosionCount() == 1 &&
            std::abs(direct.shield - (kRobotShield - 30.0f)) < 1e-3f &&
            std::abs(splashBot.shield - (kRobotShield - 10.0f)) < 1e-3f &&
            std::abs(outside.shield - kRobotShield) < 1e-3f;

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
            // Small robots (SR1/SR2) keep reduced body/camera sway while leaving
            // arm & reticle aim sway (swaggerAimYaw/Pitch) at full strength.
            hipSwagger = maxRoll > 0.01f && maxRoll < 0.018f && maxAimYaw > 0.025f;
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
    bool noLegsHalfDash = false;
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

        // Hold Ctrl + W: holding the dash button sustains the dash until max
        // distance (SR2 Dash Drive: 30 u/s, 21 u max, 30% bar cost) then hands
        // control back to the walk keys even while Ctrl stays held.
        const float dashStart = dasher.position.z;
        const float fuelFull = dasher.dashFuel();
        dashInput.setDashState(true, true);
        dashStep(kSmokeDelta);
        dashInput.setDashState(false, true);  // keep holding dash button!
        const bool ignited = dasher.dashing() &&
                             std::abs(PlayerRobot::kDashFuelCost - 0.30f) < 1e-4f;
        for (int i = 0; i < 41; ++i) dashStep(kSmokeDelta);  // 42 frames = 0.70 s
        const float dashDistance = dasher.position.z - dashStart;
        const float expectedDashDist =
            walkDistance * PlayerRobot::kDashSpeedScale * PlayerRobot::kDashDuration;
        dashHalfDistance = ignited &&
                           std::abs(fuelFull - dasher.dashFuel() -
                                    PlayerRobot::kDashFuelCost) < 0.01f &&
                           std::abs(dashDistance - expectedDashDist) < 0.75f;
        dashInput.setDashState(false, false);
        for (int i = 0; i < 3; ++i) dashStep(kSmokeDelta);  // dash expired at max distance
        dashDuration = !dasher.dashing();
        const float afterStart = dasher.position.z;
        for (int i = 0; i < 30; ++i) dashStep(kSmokeDelta);
        const float afterDistance = dasher.position.z - afterStart;
        dashDuration = dashDuration &&
                       std::abs(afterDistance -
                                PlayerRobot::kPlayerSpeed * kSmokeDelta * 30.0f) < 0.05f;

        // Multi-dash + 30% slower regen (3.9 s full bar): 3 full held dashes
        // consume 90% of the bar (leaving 10% < 30%), blocking a 4th dash until
        // fuel regenerates back above 30%, and a full empty-to-100% refill
        // takes 3.9 s (+30% over 3.0 s).
        DamageSystem fuelDamage;
        PlayerRobot fueler{fuelDamage, nullptr, nullptr};
        InputManager fuelInput;
        const auto fuelStep = [&](float dt) { fueler.update(dt, fuelInput, 0.0f, aim); };
        const auto fullDashOnce = [&]() -> bool {
            fuelInput.setDashState(true, true);
            fuelStep(kSmokeDelta);
            const bool started = fueler.dashing();
            fuelInput.setDashState(false, true);
            for (int i = 0; i < 41; ++i) fuelStep(kSmokeDelta);
            fuelInput.setDashState(false, false);
            return started;
        };
        fuelInput.setMoveState(true, false, false, false);
        // Dash 1: 1.0 -> 0.70
        const bool afterDash1 = fullDashOnce() && std::abs(fueler.dashFuel() - 0.70f) < 0.02f;
        // Dash 2 immediately: ~0.70 -> ~0.40
        const bool afterDash2 = fullDashOnce();
        // Dash 3 immediately: ~0.40 -> ~0.10
        const bool afterDash3 = fullDashOnce();
        // 4th immediate dash blocked because remaining fuel (~0.10) < 0.30
        fuelInput.setDashState(true, true);
        fuelStep(kSmokeDelta);
        fuelInput.setDashState(false, false);
        const bool blockedAfter3 = !fueler.dashing() && fueler.dashFuel() < PlayerRobot::kDashFuelCost;
        // Force empty bar to verify full 3.9 s regen (+30% over 3.0 s)
        fueler.restoreMobilityFuel(fueler.jumpjetFuel(), 0.0f);
        for (int i = 0; i < 216; ++i) fuelStep(kSmokeDelta);  // 3.6 s (< 3.9 s)
        const bool stillCoolingAt36 = fueler.dashFuel() < PlayerRobot::kDashFuelMax - 0.04f;
        for (int i = 0; i < 24; ++i) fuelStep(kSmokeDelta);   // 4.0 s (> 3.9 s)
        const bool fullAt40 =
            std::abs(fueler.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-4f &&
            std::abs(PlayerRobot::kDashCooldown - 3.9f) < 1e-4f;
        const bool rechargedDash =
            fullDashOnce() &&
            std::abs(fueler.dashFuel() - (PlayerRobot::kDashFuelMax - PlayerRobot::kDashFuelCost)) < 0.02f;
        dashCooldown = afterDash1 && afterDash2 && afterDash3 && blockedAfter3 &&
                       stillCoolingAt36 && fullAt40 && rechargedDash;

        // Ctrl with no movement key held must not dash or spend fuel.
        DamageSystem nkDamage;
        PlayerRobot nk{nkDamage, nullptr, nullptr};
        InputManager nkInput;
        nkInput.setDashState(true, true);
        nk.update(kSmokeDelta, nkInput, 0.0f, aim);
        dashNeedsMoveKey = !nk.dashing() &&
                           std::abs(nk.dashFuel() - PlayerRobot::kDashFuelMax) < 1e-5f;

        // The dash also ignites mid-air and covers the 0.70 s dash distance when held.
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
        airDasherInput.setDashState(true, true);
        airDashStep(kSmokeDelta);
        airDasherInput.setDashState(false, true);
        for (int i = 0; i < 41; ++i) airDashStep(kSmokeDelta);
        airDasherInput.setDashState(false, false);
        const float airDashDistance = airDasher.position.z - airDashStart;
        dashAirWorks = airborneAtDash &&
                       std::abs(airDasher.dashFuel() -
                                (PlayerRobot::kDashFuelMax - PlayerRobot::kDashFuelCost)) < 0.02f &&
                       std::abs(airDashDistance - PlayerRobot::kPlayerSpeed *
                                                          PlayerRobot::kDashSpeedScale *
                                                          PlayerRobot::kDashDuration) < 1.0f;

        // Space is ignored while holding dash; it works again right after releasing.
        DamageSystem sjDamage;
        PlayerRobot sj{sjDamage, nullptr, nullptr};
        InputManager sjInput;
        sjInput.setMoveState(true, false, false, false);
        sjInput.setDashState(true, true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        sjInput.setDashState(false, true);
        sjInput.setJumpState(true, true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        const bool noJumpMidDash = sj.grounded() && std::abs(sj.position.y) < 1e-5f;
        sjInput.setJumpState(false, false);
        sjInput.setDashState(false, false);
        for (int i = 0; i < 5; ++i) sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        const bool dashOver = !sj.dashing();
        sjInput.setJumpState(true, true);
        sj.update(kSmokeDelta, sjInput, 0.0f, aim);
        dashSuppressesJump = noJumpMidDash && dashOver && !sj.grounded();

        // Both legs destroyed: normal walking stays immobilized, but both
        // player and AI robots can still dash at half speed.
        DamageSystem nlDashDamage;
        PlayerRobot nlDasher{nlDashDamage, nullptr, nullptr};
        nlDasher.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        nlDasher.takePartDamage(RobotPart::LegR, 1.0e6f, {});
        InputManager nlDashInput;
        nlDashInput.setMoveState(true, false, false, false);
        const float nlWalkStart = nlDasher.position.z;
        for (int i = 0; i < 10; ++i) nlDasher.update(kSmokeDelta, nlDashInput, 0.0f, aim);
        const bool nlWalkBlocked =
            std::abs(nlDasher.position.z - nlWalkStart) < 1e-4f &&
            nlDasher.speedScale() == 0.0f &&
            std::abs(nlDasher.dashSpeedScale() - robotMove::kNoLegDashSpeedScale) < 1e-5f;

        const float nlDashStart = nlDasher.position.z;
        nlDashInput.setDashState(true, true);
        nlDasher.update(kSmokeDelta, nlDashInput, 0.0f, aim);
        nlDashInput.setDashState(false, true);
        const bool nlDashIgnited = nlDasher.dashing();
        for (int i = 0; i < 41; ++i) nlDasher.update(kSmokeDelta, nlDashInput, 0.0f, aim);
        nlDashInput.setDashState(false, false);
        const float nlDashDist = nlDasher.position.z - nlDashStart;
        const float expectedHalfDashDist =
            expectedDashDist * robotMove::kNoLegDashSpeedScale;
        const bool nlPlayerHalfOk =
            nlWalkBlocked && nlDashIgnited &&
            std::abs(nlDasher.dashFuel() -
                     (PlayerRobot::kDashFuelMax - PlayerRobot::kDashFuelCost)) < 0.02f &&
            std::abs(nlDashDist - expectedHalfDashDist) < 0.55f;

        // AI parity: an AI robot with both legs destroyed also dashes at half speed.
        Arena nlAiArena;
        std::vector<Building> nlNoBuildings;
        TacticalMap nlAiMap;
        nlAiMap.configure(&nlAiArena, &nlNoBuildings);
        nlAiMap.refreshIfNeeded(0, &nlDashDamage);
        AIRobot nlAi{nlDashDamage, nullptr, RobotClass::Standard};
        nlAi.setWorld(&nlAiArena, &nlAiMap);
        nlAi.position = Vector3{0.0f, 0.0f, 0.0f};
        nlAi.rig.position = nlAi.position;
        nlAi.teamId = 1;
        nlAi.takePartDamage(RobotPart::LegL, 1.0e6f, {});
        nlAi.takePartDamage(RobotPart::LegR, 1.0e6f, {});
        Damageable nlDummyTarget{};
        AiTargetSnapshot nlTarget{};
        nlTarget.entity = &nlDummyTarget;
        nlTarget.position = Vector3{0.0f, 0.0f, 20.0f};
        nlTarget.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
        nlTarget.health = nlTarget.maxHealth = 100.0f;
        nlTarget.shield = nlTarget.maxShield = 100.0f;
        nlTarget.teamId = 0;
        nlTarget.isPlayer = true;
        std::vector<AiTargetSnapshot> nlTargets{nlTarget};
        const Vector3 nlAiStart = nlAi.position;
        bool nlAiDashed = false;
        for (int i = 0; i < 80; ++i) {
            nlAi.update(kSmokeDelta, nlTargets);
            if (nlAi.dashing()) nlAiDashed = true;
        }
        const float nlAiMoved = Vector3Distance(nlAiStart, nlAi.position);
        const bool nlAiHalfOk =
            nlAi.speedScale() == 0.0f &&
            std::abs(nlAi.dashSpeedScale() - robotMove::kNoLegDashSpeedScale) < 1e-5f &&
            nlAiDashed &&
            std::abs(nlAiMoved - expectedHalfDashDist) < 1.25f;
        noLegsHalfDash = nlPlayerHalfOk && nlAiHalfOk;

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
        smasherInput.setDashState(true, true);
        dashSmasher.update(kSmokeDelta, smasherInput, 0.0f, aim);
        smasherInput.setDashState(false, true);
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
            input.setDashState(true, true);
            for (int i = 0; i < 60; ++i) {
                if (i > 0) input.setDashState(false, true);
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
            input.setDashState(true, true);
            for (int i = 0; i < 60; ++i) {
                if (i > 0) input.setDashState(false, true);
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
                if (layered) input.setDashState(true, true);
                const int frames = layered ? 60 : 105;
                for (int i = 0; i < frames; ++i) {
                    if (i > 0) input.setDashState(false, layered);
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
        // Keep the player near the test lane (off to the side so they don't block
        // the shot) so the shooter stays in Active AI LOD on the expanded Skirmish map.
        game.player.position = Vector3{40.0f, 0.0f, -40.0f};
        game.player.rig.position = game.player.position;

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
        bool noHighwayOverlap = true;
        for (const BuildingSpec& spec : game.cityLayout.buildings) {
            if (buildingOverlapsHighway(spec, game.cityLayout.highway, 2.0f)) {
                noHighwayOverlap = false;
                break;
            }
        }
        const CentralTowerSpec& ct = game.centralTower.spec();
        const bool landmarkOk =
            game.centralTower.enabled() &&
            ct.floors == 6 &&
            std::abs(ct.floorHeight - WeaponsFactorySystem::kFloorHeight) < 1e-3f &&
            game.centralTower.groundRoomCount() == 3 &&
            game.centralTower.secondFloorRoomCount() == 2 &&
            game.centralTower.ramps().size() >= 5 &&
            game.cityLayout.circularRoad.enabled &&
            game.cityLayout.highway.hasCentralCrossBranch;
        const bool noGrass = game.cityLayout.grass.empty();
        cityDecayLayout =
            game.buildings.size() >= 65 &&
            ruinCount >= 1 && halfCount >= 4 && topCount >= 4 &&
            weatheredCount >= 25 &&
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
            deckCount > 76 && railCount >= 112 &&
            pillarCount >= 28 && rampCount == 64 &&
            static_cast<int>(highway.ramps().size()) == 64;

        // Gaps: North & South destroyed ring chords stay open (East & West ring
        // junctions stay intact for the central East-West cross-branch!); a
        // surviving chord still resolves to the deck top.
        bool gapClear = true;
        for (int seg : makeHighwayDestroyedSegments(96)) {
            const float angle =
                2.0f * PI * (static_cast<float>(seg) + 0.5f) / 96.0f;
            if (std::fabs(std::sin(angle)) < 0.5f) continue;  // E/W branch junction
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

        // Pillar collapse: <=40% killed keeps the deck up; >40% drops every
        // deck/ramp/rail while the remaining pillars stand (rubble stays).
        std::vector<BuildingPiece*> pillars;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::Pillar) pillars.push_back(piece.get());
        }
        CollapseSystem collapse(nullptr, damage);
        collapse.setHighway(&highway);
        const std::vector<CollapseSystem::RobotTarget> noRobots;
        const size_t safeKills =
            static_cast<size_t>(std::floor(static_cast<double>(pillars.size()) * 0.40));
        for (size_t i = 0; i < safeKills; ++i) {
            damage.applyDamage(*pillars[i], 1.0e6f, pillars[i]->center, RobotPart::None);
        }
        bool deckStandingBelowThreshold = true;
        for (const auto& piece : highway.building.pieces) {
            if (piece && piece->type == PieceType::HighwayDeck &&
                piece->state != PieceState::Standing) {
                deckStandingBelowThreshold = false;
            }
        }
        damage.applyDamage(*pillars[safeKills], 1.0e6f, pillars[safeKills]->center, RobotPart::None);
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
            pillars.size() >= 28 && deckStandingBelowThreshold && upperAllFalling;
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
            aiLeadAim = lead > 0.8f && lead < 2.0f;
        }

        // 6. Head hunting: a still close target draws aim to the head box.
        {
            AiTactics tactics = freshTactics();
            AiSelfSnapshot self = craftSelf(0.0f, 0.0f, 100.0f, PlayerRobot::kDashFuelMax, 5.0f, true);
            std::vector<AiTargetSnapshot> targets{aimedAtSelf(0.0f, 20.0f)};
            for (int i = 0; i < 100; ++i) tactics.update(kSmokeDelta, self, targets);
            const AiIntent intent = tactics.update(kSmokeDelta, self, targets);
            aiHeadHunt = intent.aimPoint.y > 4.8f;

            // 6b. Multi-part targeting & immediate destroyed-part retargeting:
            //     Confirm AI aims across ALL 6 intact body parts (Head, Torso,
            //     ArmL, ArmR, LegL, LegR) at real body heights, and immediately
            //     avoids any part once destroyed!
            AiTactics partBrain = freshTactics();
            AiTargetSnapshot movingTarget = aimedAtSelf(0.0f, 35.0f);
            movingTarget.velocity = Vector3{3.5f, 0.0f, 0.0f};  // avoid stationary head-hunt lock
            bool seenPart[kRobotPartCount]{};
            bool upperAimSeen = false;
            for (int f = 0; f < 1800; ++f) {
                const AiIntent pi = partBrain.update(0.05f, self, {movingTarget});
                const int pIdx = static_cast<int>(pi.aimedPart);
                if (pIdx >= 0 && pIdx < kRobotPartCount) seenPart[pIdx] = true;
                if (pi.aimPoint.y > 4.0f) upperAimSeen = true;
            }
            bool allSixTargeted = upperAimSeen;
            for (int p = 0; p < kRobotPartCount; ++p) {
                if (!seenPart[p]) allSixTargeted = false;
            }
            // Blow off both legs and left arm: AI must IMMEDIATELY retarget to
            // intact parts and NEVER aim at any destroyed part!
            movingTarget.partDestroyed[static_cast<int>(RobotPart::LegL)] = true;
            movingTarget.partDestroyed[static_cast<int>(RobotPart::LegR)] = true;
            movingTarget.partDestroyed[static_cast<int>(RobotPart::ArmL)] = true;
            bool avoidedDestroyed = true;
            for (int f = 0; f < 240; ++f) {
                const AiIntent pi = partBrain.update(0.05f, self, {movingTarget});
                const int pIdx = static_cast<int>(pi.aimedPart);
                if (pIdx >= 0 && pIdx < kRobotPartCount && movingTarget.partDestroyed[pIdx]) {
                    avoidedDestroyed = false;
                }
            }
            aiHeadHunt = aiHeadHunt && allSixTargeted && avoidedDestroyed;
            TraceLog(LOG_INFO, "ai-part-aim-smoke: allSix=%d avoidDestroyed=%d",
                     allSixTargeted, avoidedDestroyed);
        }

        // 7. Execution: an AI whose target holds the highway deck paths up the
        //    curved ramp and fights from the elevated surface.
        {
            Game game(MatchConfig::duel());
            game.smokeMode = true;
            // Player holds the 4-lane deck centerline at the NE ramp merge (angle 45°)
            // so the wide deck hides the player from ground sightlines.
            const HighwaySpec& hw = game.cityLayout.highway;
            const HighwayRampPoint basePt = sampleHighwayRamp(hw, hw.ramps[0], 0.0f);
            const HighwayRampPoint nextPt = sampleHighwayRamp(hw, hw.ramps[0], 0.08f);
            const Vector3 approachDir = Vector3Normalize(
                Vector3{nextPt.x - basePt.x, 0.0f, nextPt.z - basePt.z});
            game.player.position = Vector3{
                hw.center.x + hw.radiusX * std::cos(hw.ramps[0].angle),
                hw.deckTop,
                hw.center.z + hw.radiusZ * std::sin(hw.ramps[0].angle)};
            game.player.rig.position = game.player.position;
            AIRobot* bot = game.aiRobots.front().get();
            // Bot starts on the ground road just ahead of the NE curved ramp mouth.
            bot->position = Vector3{basePt.x - approachDir.x * 4.0f, 0.0f,
                                    basePt.z - approachDir.z * 4.0f};
            bot->rig.position = bot->position;
            // The deck hides an elevated player from ground sightlines, so the
            // AI hears the shot and climbs after the shooter.
            bot->notifyHostileShot(game.player.position, game.player.teamId);
            std::vector<Vector3> initPath;
            const bool initPf = game.tacticalMap.findPath(bot->position, game.player.position, initPath);
            bool climbed = false;
            float maxY = 0.0f;
            for (int i = 0; i < 1500; ++i) {
                game.frame(kSmokeDelta);
                maxY = std::max(maxY, bot->position.y);
                if (bot->position.y > 8.0f) {
                    climbed = true;
                    break;
                }
            }
            aiChasesElevatedPlayer = climbed && bot->grounded();
            if (!aiChasesElevatedPlayer) {
                const Vector3 w0 = initPath.size() > 0 ? initPath[0] : Vector3{};
                const Vector3 w1 = initPath.size() > 1 ? initPath[1] : Vector3{};
                const Vector3 w2 = initPath.size() > 2 ? initPath[2] : Vector3{};
                TraceLog(LOG_INFO,
                         "dcFail: initPf=%d sz=%d w0=(%.1f,%.1f,%.1f) w1=(%.1f,%.1f,%.1f) w2=(%.1f,%.1f,%.1f) maxY=%.2f end=(%.1f,%.2f,%.1f)",
                         initPf, static_cast<int>(initPath.size()),
                         w0.x, w0.y, w0.z, w1.x, w1.y, w1.z, w2.x, w2.y, w2.z,
                         maxY, bot->position.x, bot->position.y, bot->position.z);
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
                pinned->takePartDamage(RobotPart::LegR, 1.0e6f, {});
                pinned->debugSetDashFuel(0.0f);  // pin completely (legless robots can still dash)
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

        // 2. Rotation math & extended minimap range (225u on the same 220px disc).
        {
            // Half the minimap range lands mid-disc at the extended scale.
            const Vector2 ahead = HUD::mapWorldToMinimap(
                Vector2{0.0f, HUD::kMinimapRange * 0.5f}, Vector2{0.0f, 0.0f}, 0.0f);
            const bool forwardUp = std::abs(ahead.x - 110.0f) < 0.6f &&
                                   ahead.y < 80.0f && ahead.y > 40.0f;
            const Vector2 east = HUD::mapWorldToMinimap(
                Vector2{HUD::kMinimapRange * 0.5f, 0.0f}, Vector2{0.0f, 0.0f}, PI * 0.5f);
            const bool rotated = std::abs(east.x - 110.0f) < 0.6f &&
                                 east.y < 80.0f && east.y > 40.0f;
            // A target 180u ahead (past old 75u range, inside new 225u range) lies inside disc;
            // a target 240u ahead lies outside the 106px usable disc radius.
            const Vector2 farIn = HUD::mapWorldToMinimap(
                Vector2{0.0f, 180.0f}, Vector2{0.0f, 0.0f}, 0.0f);
            const Vector2 farOut = HUD::mapWorldToMinimap(
                Vector2{0.0f, 240.0f}, Vector2{0.0f, 0.0f}, 0.0f);
            const float inDist = std::hypot(farIn.x - 110.0f, farIn.y - 110.0f);
            const float outDist = std::hypot(farOut.x - 110.0f, farOut.y - 110.0f);
            const bool extendedRangeOk =
                std::fabs(HUD::kMinimapRange - (kSensorRange + 150.0f)) < 1e-3f &&
                inDist < 104.0f && outDist > 106.0f;
            minimapMapping = forwardUp && rotated && extendedRangeOk;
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
                // Exterior walkable balconies on tall 6+ floor buildings intentionally
                // project outward beyond the facade edge.
                if (isFloor && piece->half.x <= 2.6f && piece->half.z <= 2.0f &&
                    piece->floorIndex >= 2) {
                    continue;
                }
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
                robot->rig.usesMetalTexture(game.lighting.robotMetalTexture()) &&
                robot->rig.usesWeaponTexture(game.lighting.weaponMetalTexture());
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
             dashSuppressesJump && noLegsHalfDash && walkRamDamage && ramIdleNoDamage &&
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
             "noJump=%d noLegsHalfDash=%d walkRam=%d idleRam=%d dashRam=%d gap=%d",
             dashHalfDistance, dashDuration, dashCooldown, dashNeedsMoveKey,
             dashAirWorks, dashSuppressesJump, noLegsHalfDash, walkRamDamage,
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
    // --- Deeper underground basement, enlarged/extended ramp, fortified blast gate & side room -
    bool basementSpecOk = false;
    bool basementRampWalkDown = false;
    bool basementRampWalkUp = false;
    bool basementCeilingBonk = false;
    bool basementRayOk = false;
    bool basementGateAndSideRoomOk = false;
    {
        CityLayout city = makeCityLayout();
        Arena basementArena(city.arenaSize);
        basementArena.configureLayout(city);
        const BasementSpec& b = basementArena.basement();
        // Verify deeper basement (-24u), wider/longer ramp (17u wide, 66u run),
        // Verify deeper basement (-24.0u), widened/extended SOUTH ramp (17u wide, 66u run),
        // blast gate, North side room + Small Robot Factory, and split East/West bypass lanes.
        bool hasEastBypass = false, hasWestBypass = false, rampMiddleClear = true;
        for (const CityRoad& r : city.roads) {
            const float rampMidZ = (b.rampTopZ + b.rampBottomZ) * 0.5f;
            if (std::fabs(r.center.z - rampMidZ) < 8.0f && r.center.x < -12.0f && r.center.x > -20.0f) {
                hasEastBypass = true;
            }
            if (std::fabs(r.center.z - rampMidZ) < 8.0f && r.center.x > 12.0f && r.center.x < 20.0f) {
                hasWestBypass = true;
            }
            if (r.center.z - r.half.z < rampMidZ && r.center.z + r.half.z > rampMidZ &&
                r.center.x - r.half.x < 0.0f && r.center.x + r.half.x > 0.0f) {
                rampMiddleClear = false;
            }
        }
        const float bZMin = b.center.z - b.halfZ;
        basementSpecOk = b.enabled &&
                         std::fabs(b.floorY - (-24.0f)) < 0.1f &&
                         b.halfZ * 2.0f <= 260.0f &&
                         std::fabs(bZMin - b.rampBottomZ) < 0.05f &&
                         b.rampHalfWidth >= 8.0f &&
                         (b.rampBottomZ - b.rampTopZ) >= 60.0f &&
                         b.rampTopZ < -100.0f &&
                         b.hasGate && b.hasSideRoom && b.hasSmallRobotFactory &&
                         b.hasAllySideRoom &&
                         b.pillars.size() == 13 && b.sideRoomPillars.size() == 2 &&
                         b.allyRoomPillars.size() == 2 &&
                         hasEastBypass && hasWestBypass && rampMiddleClear;

        // Walk player robot smoothly North down the South ramp from street (rampTopZ - 2, y=0)
        // through the opening fortified blast gate to basement floor (rampBottomZ + 8, y=-24.0).
        DamageSystem damage;
        PlayerRobot walker(damage, &basementArena, nullptr);
        const float rampEntryZ = b.rampTopZ - 2.0f;
        const float rampFloorZ = b.rampBottomZ + 8.0f;
        walker.position = Vector3{0.0f, 0.0f, rampEntryZ};
        walker.yaw = 0.0f;  // facing +Z (North, down the South ramp)
        InputManager input;
        input.setMoveState(true, false, false, false);
        float peakGateOpen = 0.0f;
        for (int f = 0; f < 780; ++f) {
            basementArena.updateBasement(1.0f / 60.0f, {walker.position});
            peakGateOpen = std::max(peakGateOpen, basementArena.basementGateOpenFrac());
            walker.update(1.0f / 60.0f, input, 0.0f,
                          Vector3{0.0f, walker.position.y, walker.position.z + 10.0f});
            if (walker.position.z >= rampFloorZ) break;
        }
        basementRampWalkDown = walker.position.z >= rampFloorZ - 2.0f &&
                               std::fabs(walker.position.y - (-24.0f)) < 0.2f;

        // Verify walking into the North basement side room through the 24u archway (z > sideRoomMinZ),
        // AND walking straight South OUT of the Small Robot Factory spawn cradle into the main hall!
        walker.position = Vector3{0.0f, -24.0f, b.sideRoomMinZ - 8.0f};
        walker.yaw = 0.0f;  // facing +Z into North side room
        for (int f = 0; f < 220; ++f) {
            walker.update(1.0f / 60.0f, input, 0.0f,
                          Vector3{0.0f, -24.0f, walker.position.z + 10.0f});
        }
        const bool enteredSideRoom =
            walker.position.z > b.sideRoomMinZ + 12.0f &&
            basementArena.inBasementSideRoom(walker.position.x, walker.position.z);

        // Start at factorySpawnPos facing South (PI -> -Z) and walk forward out of the doorway!
        walker.position = b.factorySpawnPos;
        walker.yaw = PI;
        for (int f = 0; f < 360; ++f) {
            walker.update(1.0f / 60.0f, input, PI,
                          Vector3{0.0f, -24.0f, walker.position.z - 10.0f});
            if (walker.position.z < b.sideRoomMinZ - 20.0f) break;
        }
        const bool exitedFactoryToMainHall =
            walker.position.z < b.sideRoomMinZ - 18.0f &&
            !basementArena.inBasementSideRoom(walker.position.x, walker.position.z);

        // Verify blast gate closes again once robots leave the gate trigger zone.
        for (int f = 0; f < 160; ++f) {
            basementArena.updateBasement(1.0f / 60.0f, {Vector3{0.0f, -24.0f, b.sideRoomMinZ + 28.0f}});
        }
        const bool gateClosedAgain = basementArena.basementGateOpenFrac() < 0.05f;
        basementGateAndSideRoomOk =
            peakGateOpen > 0.90f && gateClosedAgain && enteredSideRoom && exitedFactoryToMainHall;

        // Jump + jumpjet inside basement (away from ramp) must bonk at ceilingY.
        walker.position = Vector3{0.0f, -24.0f, 0.0f};
        input.setMoveState(false, false, false, false);
        bool capped = true;
        for (int f = 0; f < 160; ++f) {
            input.setJumpState(f == 0 || f == 8, f == 0 || f >= 8);
            walker.update(1.0f / 60.0f, input, 0.0f, Vector3{0.0f, -12.0f, 10.0f});
            if (walker.position.y + walker.rig.build().topHeight > b.ceilingY + 0.1f) {
                capped = false;
            }
        }
        input.setJumpState(false, false);
        basementCeilingBonk = capped;

        // Walk back South up the extended ramp from rampFloorZ, y=-24.0 to street rampEntryZ, y=0.
        walker.position = Vector3{0.0f, -24.0f, rampFloorZ};
        walker.yaw = PI;
        input.setMoveState(true, false, false, false);
        for (int f = 0; f < 780; ++f) {
            basementArena.updateBasement(1.0f / 60.0f, {walker.position});
            walker.update(1.0f / 60.0f, input, PI,
                          Vector3{0.0f, walker.position.y, walker.position.z - 10.0f});
            if (walker.position.z <= rampEntryZ) break;
        }
        basementRampWalkUp = walker.position.z <= b.rampTopZ + 1.0f &&
                             std::fabs(walker.position.y) < 0.2f;

        // Verify South basement walls flanking the ramp line up flush with the basement doors
        // (at z = rampBottomZ): pushing South at x=30 stops at z = rampBottomZ + radius,
        // raycast at x=30 hits the South wall right at z = rampBottomZ, and raycast through
        // the open blast doorway (x=0) passes straight onto the ramp unobstructed!
        Vector3 wallProbe{30.0f, -24.0f, b.rampBottomZ - 5.0f};
        (void)basementArena.collide(wallProbe, walker.rig.build().radius, walker.rig.build().topHeight);
        const bool southWallClamps =
            std::fabs(wallProbe.x - 30.0f) < 0.1f &&
            wallProbe.z >= b.rampBottomZ + walker.rig.build().radius - 0.1f;

        float tSouthWall = 0.0f;
        const bool hitSouthWall = basementArena.rayHitBasement(
            Ray{Vector3{30.0f, -16.0f, b.rampBottomZ + 20.0f}, Vector3{0.0f, 0.0f, -1.0f}},
            40.0f, tSouthWall);
        // Open the blast gate and verify line-of-sight straight through the open doorway!
        for (int f = 0; f < 100; ++f) {
            basementArena.updateBasement(1.0f / 60.0f, {Vector3{0.0f, -24.0f, b.rampBottomZ + 4.0f}});
        }
        float tOpenDoor = 0.0f;
        const bool hitOpenDoor = basementArena.rayHitBasement(
            Ray{Vector3{0.0f, -16.0f, b.rampBottomZ + 12.0f}, Vector3{0.0f, 0.0f, -1.0f}},
            20.0f, tOpenDoor);

        // Raycast down into open South ramp trench hits ramp (midpoint -> y=-12.0),
        // while raycast straight up inside basement hits ceilingY (-0.8).
        const float rampMidZ = (b.rampTopZ + b.rampBottomZ) * 0.5f;
        float tRamp = 0.0f;
        const bool hitRamp = basementArena.rayHitBasement(
            Ray{Vector3{0.0f, 5.0f, rampMidZ}, Vector3{0.0f, -1.0f, 0.0f}}, 35.0f, tRamp);
        float tCeil = 0.0f;
        const bool hitCeil = basementArena.rayHitBasement(
            Ray{Vector3{0.0f, -14.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f}}, 30.0f, tCeil);
        basementRayOk = hitRamp && tRamp > 14.0f && tRamp < 20.0f &&
                        hitCeil && std::fabs((-14.0f + tCeil) - b.ceilingY) < 0.25f &&
                        southWallClamps && hitSouthWall && std::fabs(tSouthWall - 20.0f) < 0.35f &&
                        !hitOpenDoor;
    }
    passed = passed && basementSpecOk && basementRampWalkDown &&
             basementRampWalkUp && basementCeilingBonk && basementRayOk &&
             basementGateAndSideRoomOk;
    TraceLog(LOG_INFO,
             "basement-smoke: spec=%d walkDown=%d walkUp=%d ceilBonk=%d ray=%d gateSide=%d",
             basementSpecOk, basementRampWalkDown, basementRampWalkUp,
             basementCeilingBonk, basementRayOk, basementGateAndSideRoomOk);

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
        rpgGame.salvageSystem.setPartDropChance(0.0f);  // isolate pure 0.2t/0.5t scrap verification
        // Keep the stationary test player alive while waiting for salvage animations
        // (AI robots now aim accurately at upper body / head instead of only legs).
        rpgGame.player.maxShield = 1.0e5f;
        rpgGame.player.shield = 1.0e5f;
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
            std::fabs(Inventory::kTorsoExplosionScrapTons - 1.0f) < 1e-4f &&
            std::fabs(Inventory::kHeadKillScrapTons - 1.0f) < 1e-4f &&
            std::fabs(afterHeadCollect -
                      (Inventory::kTorsoExplosionScrapTons +
                       Inventory::kHeadKillScrapTons)) < 1e-4f &&
            rpgGame.inventory.usedSlotCount() == 2;  // 1.0 + 1.0 = 2.0t stacks across 2 slots!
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

        // 1. Verify 5 bays: North/South city & South Base start damaged, Basement & North Base operational.
        const auto& bays = bayGame.repairBays.bays();
        bool hasNorth = false, hasSouth = false, hasBasement = false;
        bool hasNorthBase = false, hasSouthBase = false;
        bool surfaceDamaged = true, basementOperational = false;
        int northIdx = -1;
        for (size_t i = 0; i < bays.size(); ++i) {
            if (bays[i].position.y < -10.0f) {
                hasBasement = true;
                basementOperational = !bays[i].damaged;
            } else if (bays[i].position.z > 300.0f) {
                hasNorthBase = !bays[i].damaged;
            } else if (bays[i].position.z < -500.0f) {
                hasSouthBase = bays[i].damaged;
            } else if (bays[i].position.z > 60.0f) {
                hasNorth = true;
                northIdx = static_cast<int>(i);
                if (!bays[i].damaged) surfaceDamaged = false;
            } else if (bays[i].position.z < -60.0f) {
                hasSouth = true;
                if (!bays[i].damaged) surfaceDamaged = false;
            }
        }
        repairPlacementOk = bays.size() == 5 && hasNorth && hasSouth && hasNorthBase && hasSouthBase &&
                            hasBasement && surfaceDamaged && basementOperational && northIdx >= 0 &&
                            RepairBaySystem::kHalfLength >= 6.0f &&
                            RepairBaySystem::kInteriorHalfW >= 3.0f &&
                            RepairBaySystem::kOuterHeight >= 9.0f;

        const RepairBaySystem::Bay& northBay = bays[static_cast<size_t>(northIdx)];
        const Vector3 fwd = RepairBaySystem::bayForward(northBay.yaw);

        // Capture visual screenshot of the enlarged half-destroyed bay!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -17.5f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.player.yaw = std::atan2(fwd.x, fwd.z);
        bayGame.cameraController.firstPerson = true;
        bayGame.cameraController.yaw = bayGame.player.yaw;
        bayGame.cameraController.pitch = 0.08f;
        bayGame.cameraController.syncTransformAndAim();
        bayGame.updateHeadlights();
        bayGame.streetLights.update(0.5f, bayGame.camera.position);
        bayGame.lighting.update(kSmokeDelta);
        bayGame.draw();
        bayGame.draw();
        TakeScreenshot("smoke-repair-bay-damaged-3d.png");

        // Approach damaged bay from -forward side outside the portal and press [E].
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -8.2f));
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

        // Capture visual screenshot of the enlarged operational bay + articulated repair arms!
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -17.5f));
        bayGame.player.rig.position = bayGame.player.position;
        bayGame.cameraController.pitch = 0.08f;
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
        // Park AI bots far south so the North Base Titan doesn't interrupt the isolated repair-bay test.
        for (auto& bot : bayGame.aiRobots) {
            bot->position = Vector3{0.0f, 0.0f, -520.0f};
            bot->rig.position = bot->position;
        }
        bayGame.player.position = Vector3Add(northBay.position, Vector3Scale(fwd, -8.2f));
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
                // Capture active 3rd-person view of all 6 repair arms actively welding the mech!
                const bool prevFp = bayGame.cameraController.firstPerson;
                bayGame.cameraController.firstPerson = false;
                bayGame.cameraController.syncTransformAndAim();
                bayGame.draw();
                bayGame.draw();
                TakeScreenshot("smoke-repair-bay-active-3d.png");
                bayGame.cameraController.firstPerson = prevFp;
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

        // 5. Save/Load persistence: North & Basement bays stay operational while South stays damaged.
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
        bool reloadedNorthOk = false, reloadedSouthDamaged = false, reloadedBasementOk = false;
        bool reloadedNorthBaseOk = false, reloadedSouthBaseDamaged = false;
        for (const auto& b : rb) {
            if (b.position.y < -10.0f) reloadedBasementOk = !b.damaged;
            else if (b.position.z > 300.0f) reloadedNorthBaseOk = !b.damaged;
            else if (b.position.z < -500.0f) reloadedSouthBaseDamaged = b.damaged;
            else if (b.position.z > 60.0f) reloadedNorthOk = !b.damaged;
            else if (b.position.z < -60.0f) reloadedSouthDamaged = b.damaged;
        }
        repairSaveRoundTripOk =
            savedBay && loadedBay && rb.size() == 5 &&
            reloadedNorthOk && reloadedSouthDamaged && reloadedBasementOk &&
            reloadedNorthBaseOk && reloadedSouthBaseDamaged;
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
            heavyBot->yaw = 0.0f;
            heavyBot->rig.position = heavyBot->position;
            heavyBot->rig.yaw = 0.0f;
            heavyBot->shield = 0.0f;
            lGame.damageSystem.applyDamage(*heavyBot, 5000.0f, heavyBot->position,
                                           RobotPart::Torso);

            largeBot->position = Vector3{22.0f, 0.0f, 18.0f};
            largeBot->yaw = 0.0f;
            largeBot->rig.position = largeBot->position;
            largeBot->rig.yaw = 0.0f;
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
                lGame.player.rig.yaw = 0.0f;
                lGame.player.rig.pelvisYaw = 0.0f;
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

        // Also check no survival road overlaps the open South basement ramp cutout.
        bool rampRoadClean = true;
        for (const CityRoad& r : bGame.cityLayout.roads) {
            const bool overlapsX =
                (r.center.x + r.half.x > bGame.cityLayout.basement.rampX - bGame.cityLayout.basement.rampHalfWidth + 0.5f) &&
                (r.center.x - r.half.x < bGame.cityLayout.basement.rampX + bGame.cityLayout.basement.rampHalfWidth - 0.5f);
            const bool overlapsZ =
                (r.center.z + r.half.z > bGame.cityLayout.basement.rampTopZ + 0.5f) &&
                (r.center.z - r.half.z < bGame.cityLayout.basement.rampBottomZ - 0.5f);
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
        // 1. Verify exact doubled health & shields on ALL parts for SR1, SR2, Medium, Large, Titan, and Player.
        const RobotBuild sr1b = scoutSR1Build();
        const RobotBuild sb = standardBuild();
        const RobotBuild mb = heavyBuild();
        const RobotBuild lb = largeBuild();
        const RobotBuild tb = titanBuild();
        DamageSystem hpDs;
        PlayerRobot hpPlayer(hpDs, nullptr, nullptr);
        hpBoost25Ok =
            std::fabs(sr1b.torsoHealth - 175.0f) < 1e-3f &&
            std::fabs(sr1b.shield - 140.0f) < 1e-3f &&
            std::fabs(sb.torsoHealth - 250.0f) < 1e-3f &&
            std::fabs(sb.headHealth - 97.5f) < 1e-3f &&
            std::fabs(sb.armHealth - 100.0f) < 1e-3f &&
            std::fabs(sb.legHealth - 125.0f) < 1e-3f &&
            std::fabs(sb.shield - 200.0f) < 1e-3f &&
            std::fabs(mb.torsoHealth - 325.0f) < 1e-3f &&
            std::fabs(mb.shield - 260.0f) < 1e-3f &&
            std::fabs(lb.torsoHealth - 500.0f) < 1e-3f &&
            std::fabs(lb.headHealth - 195.0f) < 1e-3f &&
            std::fabs(lb.armHealth - 200.0f) < 1e-3f &&
            std::fabs(lb.legHealth - 250.0f) < 1e-3f &&
            std::fabs(lb.shield - 400.0f) < 1e-3f &&
            std::fabs(tb.torsoHealth - 1000.0f) < 1e-3f &&
            std::fabs(tb.shield - 800.0f) < 1e-3f &&
            std::fabs(hpPlayer.health - 250.0f) < 1e-3f &&
            std::fabs(hpPlayer.maxShield - 200.0f) < 1e-3f &&
            std::fabs(hpPlayer.parts[static_cast<int>(RobotPart::Head)].max - 97.5f) < 1e-3f &&
            std::fabs(hpPlayer.parts[static_cast<int>(RobotPart::ArmL)].max - 100.0f) < 1e-3f &&
            std::fabs(hpPlayer.parts[static_cast<int>(RobotPart::LegL)].max - 125.0f) < 1e-3f;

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

            // Verify Titan class takes 80% less collapse damage (0.20x) than a non-Titan!
            DamageSystem tColDs;
            std::vector<Building> tBlds;
            BuildingSpec skyA;
            skyA.position = Vector3{0.0f, 0.0f, 0.0f};
            skyA.floorsOverride = 12;  // 36u tall (> 22.2u Titan)
            skyA.seed = 777;
            tBlds.push_back(createBuilding(skyA, tColDs));
            BuildingSpec skyB = skyA;
            skyB.position = Vector3{80.0f, 0.0f, 0.0f};
            tBlds.push_back(createBuilding(skyB, tColDs));

            CollapseSystem tColSys(&tBlds, tColDs);
            AIRobot nonTitanRef(tColDs, nullptr, RobotClass::Titan);
            nonTitanRef.position = Vector3{0.0f, 0.0f, 0.0f};
            AIRobot titanClassBot(tColDs, nullptr, RobotClass::Titan);
            titanClassBot.position = Vector3{80.0f, 0.0f, 0.0f};

            // Drop one identical high-floor piece straight onto each robot so max-HP
            // clamping cannot distort the exact 0.20x (80% reduction) damage ratio.
            const auto dropOnePiece = [](Building& b, float rx) {
                for (auto& p : b.pieces) {
                    if (p && p->type == PieceType::WallPanel && p->floorIndex == 9) {
                        p->center = Vector3{rx, 24.0f, 0.0f};
                        p->state = PieceState::Falling;
                        p->fallDelay = 0.0f;
                        p->velocity = Vector3{0.0f, -5.0f, 0.0f};
                        p->spin = Vector3{};
                        break;
                    }
                }
            };
            dropOnePiece(tBlds[0], 0.0f);
            dropOnePiece(tBlds[1], 80.0f);

            std::vector<CollapseSystem::RobotTarget> tTargets{
                {&nonTitanRef, &nonTitanRef.position, nonTitanRef.build().topHeight,
                 nonTitanRef.build().radius, true, false},
                {&titanClassBot, &titanClassBot.position, titanClassBot.build().topHeight,
                 titanClassBot.build().radius, true, true},
            };
            const float refBefore = nonTitanRef.totalPartsHealth() + tColDs.getShield(nonTitanRef);
            const float titBefore = titanClassBot.totalPartsHealth() + tColDs.getShield(titanClassBot);
            for (int f = 0; f < 120; ++f) {
                tColSys.update(kSmokeDelta, tTargets);
            }
            const float refDmg = refBefore - (nonTitanRef.totalPartsHealth() + tColDs.getShield(nonTitanRef));
            const float titDmg = titBefore - (titanClassBot.totalPartsHealth() + tColDs.getShield(titanClassBot));
            const bool titanReduce80Ok =
                refDmg >= CollapseSystem::kFallDamageMin &&
                titDmg > 0.5f &&
                std::fabs((titDmg / refDmg) - CollapseSystem::kTitanFallDamageMultiplier) < 1e-3f;
            largeTallTakesDmgOk = largeTallTakesDmgOk && titanReduce80Ok;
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

    // --- Expanded Destructible East Weapons Factory Compound + 40 Survival AI Robots ---
    bool wfLayoutOk = false;
    bool wfWallsHalfCollapsedOk = false;
    bool wfExtraRoomsOk = false;
    bool wfRampTopClearOk = false;
    bool wfDestructibleOk = false;
    bool wfPatrolsOk = false;
    bool wfCount40Ok = false;
    {
        Game wfGame(MatchConfig::survival());
        wfGame.smokeMode = true;

        const WeaponsFactorySystem& wf = wfGame.weaponsFactory;
        const MilitaryBaseSystem& mb = wfGame.militaryBase;
        const auto& facs = wf.facilityFootprints();
        const auto areaOf = [](const WeaponsFactorySystem::FacilityFootprint& f) {
            return (f.maxXZ.x - f.minXZ.x) * (f.maxXZ.y - f.minXZ.y);
        };
        wfLayoutOk = wf.enabled() && wf.spec().center.x < -250.0f &&
                     wf.spec().halfX >= 105.0f && wf.spec().halfZ >= 140.0f &&
                     facs.size() == 3 &&
                     areaOf(facs[0]) < areaOf(facs[1]) &&
                     areaOf(facs[1]) < areaOf(facs[2]) &&
                     wf.ramps().size() == 5;

        const int standW = wf.standingWallSegments();
        const int collW = wf.collapsedWallSegments();
        wfWallsHalfCollapsedOk =
            standW > 0 && collW > 0 && std::abs(standW - collW) <= 2;

        wfCount40Ok = wfGame.aiRobots.size() == kMaxSurvivalAiRobots &&
                      wfGame.aiSpawns.size() == kMaxSurvivalAiRobots;

        // Verify 2 extra ground-floor rooms + 1 extra 2nd-floor room per building
        // and that doorways + room interiors are clear for a Medium (Heavy) robot!
        const float medR = heavyBuild().radius;
        const float medTop = heavyBuild().topHeight;
        bool roomsMetaOk = (facs.size() == 3);
        for (const auto& f : facs) {
            roomsMetaOk = roomsMetaOk &&
                          (f.groundExtraRooms == 2) &&
                          (f.secondFloorExtraRooms == 1);
        }
        const bool hgRoomsClear =
            !wf.isBlockedXZ(Vector3{-282.0f, 0.0f, -110.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-270.0f, 0.0f, -110.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-282.0f, 0.0f, -67.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-270.0f, 0.0f, -67.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-282.0f, 13.0f, -104.0f}, medR, 13.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-270.0f, 13.0f, -104.0f}, medR, 13.0f, medTop);
        const bool rfRoomsClear =
            !wf.isBlockedXZ(Vector3{-288.0f, 0.0f, 52.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-288.0f, 0.0f, 106.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-288.0f, 13.0f, 92.0f}, medR, 13.0f, medTop);
        const bool rkRoomsClear =
            !wf.isBlockedXZ(Vector3{-396.0f, 0.0f, -90.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-396.0f, 0.0f, -8.0f}, medR, 0.0f, medTop) &&
            !wf.isBlockedXZ(Vector3{-396.0f, 13.0f, -30.0f}, medR, 13.0f, medTop);
        wfExtraRoomsOk = roomsMetaOk && hgRoomsClear && rfRoomsClear && rkRoomsClear;

        // Verify tall floor headroom AND unobstructed ramp-top walk-off for a
        // Medium (Heavy) robot on Weapons Factory ramps AND Military Base HQ ramp!
        const float clearFloorH =
            WeaponsFactorySystem::kFloorHeight - WeaponsFactorySystem::kSlabThickness;
        const float rMidY = wf.groundHeight(Vector3{-261.5f, 6.5f, -98.0f}, 6.5f, 1.0f);
        const float f1TopY = wf.groundHeight(Vector3{-234.0f, 13.0f, -62.0f}, 13.0f, 1.0f);
        const float f0Ceil = wf.ceilingAbove(Vector3{-234.0f, 0.0f, -62.0f}, 0.0f);

        auto walkRampWF = [&](float x, float zStart, float zGoal, float yStart, float yGoal) {
            Vector3 p{x, yStart, zStart};
            const float step = (zGoal > zStart) ? 0.45f : -0.45f;
            for (int s = 0; s < 220; ++s) {
                p.z += step;
                bool blk = false;
                const float gh = wf.groundHeight(p, p.y, 1.6f, &blk);
                if (!blk && gh > p.y - 2.0f) p.y = gh;
                wf.collide(p, medR, medTop);
                if ((step > 0.0f && p.z >= zGoal) || (step < 0.0f && p.z <= zGoal)) break;
            }
            const bool reachedZ = (step > 0.0f) ? (p.z >= zGoal - 2.0f) : (p.z <= zGoal + 2.0f);
            return reachedZ && std::fabs(p.y - yGoal) < 0.45f;
        };
        const bool hgRamp0Walk = walkRampWF(-261.5f, -120.0f, -62.0f, 0.0f, 13.0f);
        const bool rfRamp0Walk = walkRampWF(-265.5f, 40.0f, 96.0f, 0.0f, 13.0f);
        const bool rfRamp1Walk = walkRampWF(-224.5f, 112.0f, 58.0f, 13.0f, 26.0f);

        // Also test Military Base HQ Ramp 0 top traversal!
        bool hqRamp0Walk = false;
        {
            Vector3 p{-60.5f, 0.0f, 430.0f};
            for (int s = 0; s < 200; ++s) {
                p.z += 0.45f;
                bool blk = false;
                const float gh = mb.groundHeight(p, p.y, 1.6f, &blk);
                if (!blk && gh > p.y - 2.0f) p.y = gh;
                mb.collide(p, medR, medTop);
                if (p.z >= 480.0f) break;
            }
            hqRamp0Walk = (p.z >= 477.0f) &&
                          std::fabs(p.y - MilitaryBaseSystem::kHqFloorHeight) < 0.45f;
        }
        wfRampTopClearOk =
            (clearFloorH > medTop + 1.0f) && (f0Ceil > medTop + 1.0f) &&
            std::fabs(rMidY - 6.5f) < 0.35f &&
            std::fabs(f1TopY - WeaponsFactorySystem::kFloorHeight) < 0.25f &&
            hgRamp0Walk && rfRamp0Walk && rfRamp1Walk && hqRamp0Walk;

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

        // Visual screenshots BEFORE destroying walls:
        // (1) East compound approach showing detailed walls & 3 expanded halls;
        // (2) Rocket Foundry interior showing wide ramp + extra room doorway;
        // (3) Military Base walls, guard tower & detailed robot factory facades!
        wfGame.camera.position = Vector3{-172.0f, 34.0f, -18.0f};
        wfGame.camera.target = Vector3{-315.0f, 12.0f, -12.0f};
        wfGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        wfGame.camera.fovy = 64.0f;
        wfGame.hud.setPointerLocked(true);
        wfGame.updateHeadlights();
        wfGame.lighting.update(kSmokeDelta);
        wfGame.draw();
        wfGame.draw();
        TakeScreenshot("smoke-east-factory-yard.png");

        wfGame.camera.position = Vector3{-340.0f, 6.5f, 16.0f};
        wfGame.camera.target = Vector3{-376.0f, 6.5f, -58.0f};
        wfGame.camera.fovy = 68.0f;
        wfGame.updateHeadlights();
        wfGame.lighting.update(kSmokeDelta);
        wfGame.draw();
        wfGame.draw();
        TakeScreenshot("smoke-east-factory-interior.png");

        wfGame.camera.position = Vector3{-58.0f, 22.0f, 326.0f};
        wfGame.camera.target = Vector3{18.0f, 14.0f, 430.0f};
        wfGame.camera.fovy = 64.0f;
        wfGame.updateHeadlights();
        wfGame.lighting.update(kSmokeDelta);
        wfGame.draw();
        wfGame.draw();
        TakeScreenshot("smoke-military-base-detail.png");

        // Verify Weapons Factory compound walls & building walls are truly destructible:
        // shooting/damaging them destroys the piece, opens passable XZ collision, and re-bakes!
        BuildingPiece* wallTarget = nullptr;
        BuildingPiece* bldTarget = nullptr;
        for (const auto& up : wf.destructiblePieces()) {
            if (!up || up->health <= 0.0f) continue;
            // Find a standing perimeter wall panel near west wall (x ~ -202)
            if (!wallTarget && up->type == PieceType::WallPanel &&
                up->center.x > -206.0f && up->center.y < 10.0f &&
                up->half.z > 4.0f) {
                wallTarget = up.get();
            }
            // Find a ground-floor building exterior wall panel on Handgun Plant
            if (!bldTarget && up->type == PieceType::WallPanel &&
                up->center.x < -215.0f && up->center.x > -296.0f &&
                up->center.z < -44.0f && up->center.y < 10.0f) {
                bldTarget = up.get();
            }
        }
        bool wallDestroyedOpensGap = false;
        bool bldDestroyedOpensGap = false;
        if (wallTarget && bldTarget) {
            const Vector3 wp = Vector3{wallTarget->center.x, 0.0f, wallTarget->center.z};
            const Vector3 bp = Vector3{bldTarget->center.x, 0.0f, bldTarget->center.z};
            const bool wallBlockedBefore = wf.isBlockedXZ(wp, 0.6f, 0.0f, medTop);
            const bool bldBlockedBefore = wf.isBlockedXZ(bp, 0.6f, 0.0f, medTop);
            wfGame.damageSystem.applyDamage(*wallTarget, 9999.0f, wallTarget->center);
            wfGame.damageSystem.applyDamage(*bldTarget, 9999.0f, bldTarget->center);
            const bool wallBlockedAfter = wf.isBlockedXZ(wp, 0.6f, 0.0f, medTop);
            const bool bldBlockedAfter = wf.isBlockedXZ(bp, 0.6f, 0.0f, medTop);
            // Trigger dynamic zone VBO re-bake cleanly
            wfGame.camera.position = Vector3{-172.0f, 34.0f, -18.0f};
            wfGame.camera.target = Vector3{-315.0f, 12.0f, -12.0f};
            wfGame.draw();
            wallDestroyedOpensGap = wallBlockedBefore && !wallBlockedAfter &&
                                    wallTarget->health <= 0.0f;
            bldDestroyedOpensGap = bldBlockedBefore && !bldBlockedAfter &&
                                   bldTarget->health <= 0.0f;
        }
        wfDestructibleOk =
            wf.destructibleWallPieceCount() >= 20 &&
            wf.destructibleBuildingPieceCount() >= 100 &&
            wallDestroyedOpensGap && bldDestroyedOpensGap;
    }
    passed = passed && wfLayoutOk && wfWallsHalfCollapsedOk && wfExtraRoomsOk &&
             wfRampTopClearOk && wfDestructibleOk && wfPatrolsOk && wfCount40Ok;
    TraceLog(LOG_INFO,
             "weapons-factory-smoke: layout=%d halfWalls=%d extraRooms=%d rampTopClear=%d destructible=%d patrols=%d ai40=%d",
             wfLayoutOk, wfWallsHalfCollapsedOk, wfExtraRoomsOk, wfRampTopClearOk,
             wfDestructibleOk, wfPatrolsOk, wfCount40Ok);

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

        detailGame.camera.position = Vector3{0.0f, 18.0f, -145.0f};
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
            if (b.origin.z > -150.0f && b.origin.z < 150.0f &&
                std::fabs(b.origin.x) < 220.0f && !b.pieces.empty()) {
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
        const Vector3 titanCenter = detailGame.cityLayout.survivalTitanSpawn;
        const bool titanInEastWasteland =
            survTitanPtr != nullptr &&
            Vector3Distance(survTitanPtr->position, titanCenter) < 35.0f &&
            survTitanPtr->position.x < -800.0f && survTitanPtr->position.x > -1000.0f;
        const bool titanSurvivalSpawnOk =
            survTitans == 1 && survLarge == 2 && titanInEastWasteland &&
            detailGame.aiRobots.size() == kMaxSurvivalAiRobots;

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

        // --- Inventory right-click dropdown menu (Equip + Scrap +0.2t) -------
        bool invMenuOpenOk = false;
        bool invMenuEquipOk = false;
        bool invMenuScrapOk = false;
        bool invMenuFullScrapOk = false;
        {
            detailGame.inventory.clear();
            detailGame.mechLoadout.resetToStock();
            detailGame.mechLoadout.syncToRobot(detailGame.player);
            detailGame.inventory.setOpen(true);

            // Populate slot 0: Scrap Metal (0.5t), slot 1: Laser Rifle (0.8t),
            // slot 2: Shoulder Rocket Pod (1.0t), slot 3: Laser Pistol (0.4t).
            detailGame.inventory.addItem(ItemId::ScrapMetal, 0.5f);
            detailGame.inventory.addItem(ItemId::LaserRifle, 0.8f);
            detailGame.inventory.addItem(ItemId::ShoulderRocketPod, 1.0f);
            detailGame.inventory.addItem(ItemId::LaserPistol, 0.4f);

            // Raw Scrap Metal must NOT open the Equip/Scrap dropdown.
            const Rectangle scrapRect = detailGame.inventory.overlaySlotRect(0);
            const bool scrapIgnored = !detailGame.inventory.openContextMenu(
                0, Vector2{scrapRect.x + 10.0f, scrapRect.y + 10.0f});

            // Right-clicking the Laser Rifle opens the dropdown on slot 1.
            const Rectangle rifleRect = detailGame.inventory.overlaySlotRect(1);
            const bool rifleOpened = detailGame.inventory.openContextMenu(
                1, Vector2{rifleRect.x + rifleRect.width * 0.5f,
                           rifleRect.y + rifleRect.height * 0.5f});
            const Inventory::ContextMenuLayout menuLay =
                detailGame.inventory.computeContextMenuLayout();
            invMenuOpenOk = scrapIgnored && rifleOpened &&
                            detailGame.inventory.isContextMenuOpen() &&
                            detailGame.inventory.contextMenuSlot() == 1 &&
                            menuLay.equipBtn.width > 120.0f &&
                            menuLay.scrapBtn.width > 120.0f &&
                            menuLay.panel.x >= 0.0f &&
                            menuLay.panel.x + menuLay.panel.width <=
                                static_cast<float>(GetScreenWidth());

            // Capture visual screenshot showing the right-click dropdown open on Laser Rifle.
            detailGame.draw();
            detailGame.draw();
            TakeScreenshot("smoke-inventory-menu.png");

            // 1. Equip action on Laser Rifle equips across both hands & returns both pistols.
            std::string equipMsg;
            const bool equippedRifle = detailGame.mechLoadout.equipBestSlotFromInventory(
                1, detailGame.inventory, detailGame.player, &equipMsg);
            // Equip action on Shoulder Rocket Pod equips into empty Left Shoulder slot.
            const bool equippedRocket = detailGame.mechLoadout.equipBestSlotFromInventory(
                2, detailGame.inventory, detailGame.player, &equipMsg);
            invMenuEquipOk =
                equippedRifle && detailGame.mechLoadout.hasTwoHandedRifle() &&
                detailGame.player.rig.build().weaponLoadout == WeaponLoadout::TwoHandedRifle &&
                equippedRocket && detailGame.mechLoadout.hasShoulderRocket(true) &&
                detailGame.mechLoadout.hasShoulderRocket(false);

            // 2. Scrap action on Laser Pistol (slot 3) destroys it and adds +0.2t Scrap Metal.
            const float scrapBefore = detailGame.inventory.totalWeightOf(ItemId::ScrapMetal);
            std::string scrapMsg;
            const bool scrappedPistol = detailGame.inventory.scrapSlot(3, &scrapMsg);
            const float scrapAfter = detailGame.inventory.totalWeightOf(ItemId::ScrapMetal);
            invMenuScrapOk =
                scrappedPistol &&
                detailGame.inventory.slots()[3].empty() &&
                std::fabs((scrapAfter - scrapBefore) - Inventory::kScrapItemYieldTons) < 1e-4f;

            // 3. Full-cargo edge case (10/10 slots, 9.8t): scrapping a 0.8t Rifle
            //    must STILL destroy the rifle and cleanly add +0.2t Scrap Metal!
            detailGame.inventory.clear();
            for (int i = 0; i < 9; ++i) {
                detailGame.inventory.setSlot(i, ItemId::ScrapMetal, 1.0f);
            }
            detailGame.inventory.setSlot(9, ItemId::LaserRifle, 0.8f);
            const bool scrappedFull = detailGame.inventory.scrapSlot(9, &scrapMsg);
            invMenuFullScrapOk =
                scrappedFull &&
                std::fabs(detailGame.inventory.totalWeightOf(ItemId::ScrapMetal) - 9.2f) < 1e-4f &&
                std::fabs(detailGame.inventory.totalWeightOf(ItemId::LaserRifle)) < 1e-4f;

            detailGame.inventory.setOpen(false);
        }
        const bool invMenuAllOk =
            invMenuOpenOk && invMenuEquipOk && invMenuScrapOk && invMenuFullScrapOk;
        passed = passed && invMenuAllOk;
        TraceLog(LOG_INFO,
                 "inventory-context-menu-smoke: open=%d equip=%d scrap=%d fullScrap=%d",
                 invMenuOpenOk, invMenuEquipOk, invMenuScrapOk, invMenuFullScrapOk);

        // --- Sound Effects smoke test (weapons, shields, robot hits, explosions, destructions) ---
        bool sfxLoadedOk = false;
        bool sfxGatlingHalfOk = false;
        bool sfxPlayerTriggersOk = false;
        bool sfxAiTriggersOk = false;
        bool sfxHitAndExplodeOk = false;
        bool sfxDestroyTriggersOk = false;
        bool sfxFootstepHalfAndTriggersOk = false;
        {
            detailGame.soundSystem.setMuted(true);
            detailGame.soundSystem.resetPlayCounts();

            bool allBanksLoaded = detailGame.soundSystem.isReady();
            for (int si = 0; si < SoundSystem::kSoundKindCount; ++si) {
                if (detailGame.soundSystem.frameCount(static_cast<WeaponSound>(si)) == 0u) {
                    allBanksLoaded = false;
                }
            }
            const unsigned int hgFrames = detailGame.soundSystem.frameCount(WeaponSound::Handgun);
            const unsigned int gtFrames = detailGame.soundSystem.frameCount(WeaponSound::Gatling);
            sfxLoadedOk = allBanksLoaded;
            sfxGatlingHalfOk = (hgFrames > 0u) && (gtFrames == hgFrames / 2u);

            // Player Dual Pistols -> Handgun, Player Rifle -> Rifle, Player Rocket -> Rocket
            detailGame.mechLoadout.resetToStock();
            detailGame.mechLoadout.syncToRobot(detailGame.player);
            detailGame.player.energy = detailGame.player.maxEnergy;
            const Vector3 aimAhead = Vector3Add(detailGame.player.position, Vector3{0.0f, 3.0f, 30.0f});
            detailGame.firePlayerVolley(&aimAhead);
            const bool playerHandgunTriggered =
                detailGame.soundSystem.playCount(WeaponSound::Handgun) >= 1;

            detailGame.inventory.clear();
            detailGame.inventory.addItem(ItemId::LaserRifle, 0.8f);
            detailGame.mechLoadout.equipBestSlotFromInventory(
                0, detailGame.inventory, detailGame.player);
            detailGame.player.energy = detailGame.player.maxEnergy;
            detailGame.firePlayerVolley(&aimAhead);
            const bool playerRifleTriggered =
                detailGame.soundSystem.playCount(WeaponSound::Rifle) >= 1;

            detailGame.fireRocket();
            const bool playerRocketTriggered =
                detailGame.soundSystem.playCount(WeaponSound::Rocket) >= 1;
            sfxPlayerTriggersOk =
                playerHandgunTriggered && playerRifleTriggered && playerRocketTriggered;

            // AI Gatling, AI Rifle/Turret, AI Rocket, AI Artillery Cannon
            detailGame.soundSystem.resetPlayCounts();
            AIRobot* smallForSfx = nullptr;
            AIRobot* mediumForSfx = nullptr;
            AIRobot* largeForSfx = nullptr;
            AIRobot* titanForSfx = nullptr;
            // Search backwards so index-0 Heavy bot stays alive for the screenshot below.
            for (auto it = detailGame.aiRobots.rbegin(); it != detailGame.aiRobots.rend(); ++it) {
                AIRobot* bot = it->get();
                if (!detailGame.damageSystem.isAlive(*bot)) continue;
                switch (bot->build().robotClass) {
                    case RobotClass::ScoutSR1:
                    case RobotClass::Standard:
                        if (smallForSfx == nullptr) smallForSfx = bot;
                        break;
                    case RobotClass::Heavy:
                        if (mediumForSfx == nullptr) mediumForSfx = bot;
                        break;
                    case RobotClass::Large:
                        if (largeForSfx == nullptr) largeForSfx = bot;
                        break;
                    case RobotClass::Titan:
                        if (titanForSfx == nullptr) titanForSfx = bot;
                        break;
                }
            }
            if (titanForSfx != nullptr && largeForSfx != nullptr) {
                const Vector3 tAim = Vector3Add(titanForSfx->position, Vector3{0.0f, 4.0f, 50.0f});
                LaserShot gtShot{titanForSfx->rig.muzzleWorld(true), Vector3{}, tAim,
                                 titanForSfx, true, false, Vector3{}, Vector3{}, false, false,
                                 300.0f, 1.25f, 0.35f, LaserWeaponKind::Gatling};
                detailGame.handleAiShot(*titanForSfx, gtShot);
                detailGame.handleAiTurretShot(*titanForSfx, gtShot);
                detailGame.handleAiRocket(*largeForSfx, largeForSfx->rig.rocketMuzzleWorld(true),
                                          Vector3{0.0f, 0.0f, 1.0f});
                const Vector3 artVel = RocketSystem::computeArtilleryVelocity(
                    titanForSfx->rig.artilleryMuzzleWorld(), tAim);
                detailGame.handleAiArtillery(*titanForSfx,
                                             titanForSfx->rig.artilleryMuzzleWorld(), artVel);
                sfxAiTriggersOk =
                    detailGame.soundSystem.playCount(WeaponSound::Gatling) >= 1 &&
                    detailGame.soundSystem.playCount(WeaponSound::Rifle) >= 1 &&
                    detailGame.soundSystem.playCount(WeaponSound::Rocket) >= 1 &&
                    detailGame.soundSystem.playCount(WeaponSound::ArtilleryCannon) >= 1;
            }

            // Shield-hit, unshielded robot-hit, and rocket/artillery explosion SFX
            detailGame.soundSystem.resetPlayCounts();
            if (smallForSfx != nullptr) {
                const Vector3 torsoTarget = Vector3Add(
                    smallForSfx->position,
                    Vector3{0.0f, smallForSfx->build().torsoTopY - 0.5f, 0.0f});
                const Vector3 closeMuzzle = Vector3Add(torsoTarget, Vector3{0.0f, 0.0f, 3.0f});

                // Active shield hits: handgun & gatling -> HandgunShieldHit, rifle -> RifleShieldHit
                smallForSfx->shield = 100.0f;
                LaserShot hitShot{closeMuzzle, Vector3{}, torsoTarget, &detailGame.player,
                                  true, false, Vector3{}, Vector3{}, false, false,
                                  200.0f, 5.0f, 0.0f, LaserWeaponKind::Handgun};
                detailGame.laserSystem.fire(hitShot);
                const uint64_t hgShCount =
                    detailGame.soundSystem.playCount(WeaponSound::HandgunShieldHit);
                hitShot.weaponKind = LaserWeaponKind::Gatling;
                detailGame.laserSystem.fire(hitShot);
                const uint64_t gtShCount =
                    detailGame.soundSystem.playCount(WeaponSound::HandgunShieldHit);
                hitShot.weaponKind = LaserWeaponKind::Rifle;
                detailGame.laserSystem.fire(hitShot);
                const uint64_t rfShCount =
                    detailGame.soundSystem.playCount(WeaponSound::RifleShieldHit);

                // Unshielded hits: handgun & gatling -> HandgunRobotHit, rifle -> RifleRobotHit
                smallForSfx->shield = 0.0f;
                hitShot.weaponKind = LaserWeaponKind::Handgun;
                detailGame.laserSystem.fire(hitShot);
                const uint64_t hgRbCount =
                    detailGame.soundSystem.playCount(WeaponSound::HandgunRobotHit);
                hitShot.weaponKind = LaserWeaponKind::Gatling;
                detailGame.laserSystem.fire(hitShot);
                const uint64_t gtRbCount =
                    detailGame.soundSystem.playCount(WeaponSound::HandgunRobotHit);
                hitShot.weaponKind = LaserWeaponKind::Rifle;
                detailGame.laserSystem.fire(hitShot);
                const uint64_t rfRbCount =
                    detailGame.soundSystem.playCount(WeaponSound::RifleRobotHit);

                // Rocket & artillery shell detonations
                const Vector3 expOrigin{220.0f, 3.0f, 220.0f};
                detailGame.rocketSystem.fireIndependent(
                    expOrigin, Vector3{0.0f, -1.0f, 0.0f}, &detailGame.player);
                detailGame.rocketSystem.fireArtilleryShell(
                    expOrigin, Vector3{0.0f, -50.0f, 0.0f}, &detailGame.player);
                detailGame.rocketSystem.update(0.12f);

                sfxHitAndExplodeOk =
                    hgShCount == 1u && gtShCount == 2u && rfShCount == 1u &&
                    hgRbCount == 1u && gtRbCount == 2u && rfRbCount == 1u &&
                    detailGame.soundSystem.playCount(WeaponSound::RocketExplosion) >= 1u &&
                    detailGame.soundSystem.playCount(WeaponSound::ArtilleryExplosion) >= 1u;
            }

            // Robot destruction SFX for Small, Medium, Large, and Titan classes
            detailGame.soundSystem.resetPlayCounts();
            if (smallForSfx != nullptr && mediumForSfx != nullptr &&
                largeForSfx != nullptr && titanForSfx != nullptr) {
                for (AIRobot* bot : {smallForSfx, mediumForSfx, largeForSfx, titanForSfx}) {
                    bot->shield = 0.0f;
                    detailGame.damageSystem.applyDamage(*bot, 99999.0f, bot->position,
                                                        RobotPart::Torso);
                }
                sfxDestroyTriggersOk =
                    detailGame.soundSystem.playCount(WeaponSound::SmallRobotDestroyed) >= 1u &&
                    detailGame.soundSystem.playCount(WeaponSound::MediumRobotDestroyed) >= 1u &&
                    detailGame.soundSystem.playCount(WeaponSound::LargeRobotDestroyed) >= 1u &&
                    detailGame.soundSystem.playCount(WeaponSound::TitanRobotDestroyed) >= 1u;
            }
            // Footstep SFX: full uncropped footsteps.ogg clip, triggered by walking
            // for the player AND all AI robot classes (SR1, SR2, Med, Large, Titan).
            {
                const unsigned int ftSrc = detailGame.soundSystem.footstepSourceFrames();
                const unsigned int ftLoaded = detailGame.soundSystem.frameCount(WeaponSound::Footstep);
                const bool fullClipOk = (ftSrc > 0u) && (ftLoaded == ftSrc);

                detailGame.soundSystem.resetPlayCounts();
                const Vector3 savedP = detailGame.player.position;
                detailGame.player.position = Vector3{0.0f, 0.0f, 160.0f};
                detailGame.player.yaw = 0.0f;
                detailGame.player.rig.yaw = 0.0f;
                detailGame.player.rig.pelvisYaw = 0.0f;
                const Vector3 pWalkAim{0.0f, 2.0f, 220.0f};
                detailGame.input.setMoveState(true, false, false, false);
                for (int f = 0; f < 60; ++f) {
                    detailGame.player.update(kSmokeDelta, detailGame.input, 0.0f, pWalkAim);
                }
                detailGame.input.setMoveState(false, false, false, false);
                detailGame.player.position = savedP;
                const bool playerStepsOk =
                    detailGame.soundSystem.playCount(WeaponSound::Footstep) >= 1u;

                bool allClassesStepOk = true;
                const std::vector<AiTargetSnapshot> noTargets;
                for (RobotClass cls : {RobotClass::ScoutSR1, RobotClass::Standard,
                                       RobotClass::Heavy, RobotClass::Large,
                                       RobotClass::Titan}) {
                    DamageSystem fDs;
                    AIRobot walker(fDs, nullptr, cls);
                    walker.position = Vector3{0.0f, 0.0f, 0.0f};
                    walker.yaw = 0.0f;
                    walker.rig.pelvisYaw = 0.0f;
                    walker.setMarchWaypoints({Vector3{0.0f, 0.0f, 200.0f}},
                                             Vector3{0.0f, 0.0f, 200.0f});
                    int stepsFired = 0;
                    walker.onFootstep([&](const Vector3& pos) {
                        ++stepsFired;
                        detailGame.soundSystem.playWeapon(WeaponSound::Footstep, pos, false);
                    });
                    for (int f = 0; f < 180; ++f) {
                        walker.update(kSmokeDelta, noTargets);
                    }
                    if (stepsFired < 1) allClassesStepOk = false;
                }
                // Verify vicinity spatial footstep audibility:
                // 1) A nearby AI robot walking 28u to the listener's right produces
                //    strong audible footsteps with right-channel stereo panning (< 0.42),
                //    even when the player is stepping at the exact same instant.
                // 2) A distant AI robot walking 260u away stays silent (does not consume
                //    audible footstep triggers).
                Camera3D listenCam{};
                listenCam.position = Vector3{0.0f, 3.0f, 0.0f};
                listenCam.target   = Vector3{0.0f, 3.0f, 10.0f};  // looking +Z -> right is -X
                listenCam.up       = Vector3{0.0f, 1.0f, 0.0f};
                detailGame.soundSystem.setListener(listenCam);
                detailGame.soundSystem.resetPlayCounts();

                // Player steps first, then nearby AI steps on the right (-X = -28u).
                detailGame.handleFootstep(Vector3{0.0f, 0.0f, 0.0f}, RobotClass::Standard, true);
                const uint64_t afterPlayerAudible = detailGame.soundSystem.audibleFootstepCount();
                detailGame.handleFootstep(Vector3{-28.0f, 0.0f, 4.0f}, RobotClass::Standard, false);
                const bool nearbyHeardOk =
                    detailGame.soundSystem.audibleFootstepCount() == afterPlayerAudible + 1u &&
                    detailGame.soundSystem.lastFootstepVolume() >= 0.55f &&
                    detailGame.soundSystem.lastFootstepPan() < 0.42f;

                // Distant SR2 beyond 160u range must remain silent.
                const uint64_t beforeFarAudible = detailGame.soundSystem.audibleFootstepCount();
                detailGame.handleFootstep(Vector3{0.0f, 0.0f, 260.0f}, RobotClass::Standard, false);
                const bool distantSilentOk =
                    detailGame.soundSystem.audibleFootstepCount() == beforeFarAudible;

                // Giant Titan at 240u is still audible due to its larger vicinity radius (330u).
                detailGame.soundSystem.resetPlayCounts();
                detailGame.handleFootstep(Vector3{0.0f, 0.0f, 240.0f}, RobotClass::Titan, false);
                const bool titanRangeOk =
                    detailGame.soundSystem.audibleFootstepCount() == 1u;

                sfxFootstepHalfAndTriggersOk =
                    fullClipOk && playerStepsOk && allClassesStepOk &&
                    nearbyHeardOk && distantSilentOk && titanRangeOk;
            }
        }
        const bool sfxAllOk =
            sfxLoadedOk && sfxGatlingHalfOk && sfxPlayerTriggersOk &&
            sfxAiTriggersOk && sfxHitAndExplodeOk && sfxDestroyTriggersOk &&
            sfxFootstepHalfAndTriggersOk;
        passed = passed && sfxAllOk;
        TraceLog(LOG_INFO,
                 "weapon-sound-smoke: loaded=%d gatlingHalf=%d player=%d ai=%d hitsExplode=%d destroy=%d footsteps=%d",
                 sfxLoadedOk, sfxGatlingHalfOk, sfxPlayerTriggersOk, sfxAiTriggersOk,
                 sfxHitAndExplodeOk, sfxDestroyTriggersOk, sfxFootstepHalfAndTriggersOk);

        // --- Sleek Medium Robot + Medium Shoulder Rocket + Sharp Weapons showcase ---
        bool medProportionsOk = false;
        bool medShoulderRocketOk = false;
        {
            const RobotBuild med = heavyBuild();
            const float legRatio = med.legHeight / med.topHeight;
            const float widthRatio = med.torsoTopWidth / med.topHeight;
            medProportionsOk =
                legRatio >= 0.40f && widthRatio <= 0.38f &&
                med.topHeight > 9.8f && med.topHeight < 11.2f &&
                med.shoulderRocketRight;

            DamageSystem mDs;
            Arena mArena(400.0f);
            std::vector<Building> mEmpty;
            TacticalMap mMap;
            mMap.configure(&mArena, &mEmpty);
            mMap.refreshIfNeeded(1);
            AIRobot medBot(mDs, nullptr, RobotClass::Heavy);
            medBot.teamId = kEnemyTeam;
            medBot.position = Vector3{0.0f, 0.0f, 0.0f};
            medBot.yaw = 0.0f;
            medBot.rig.position = medBot.position;
            medBot.rig.yaw = 0.0f;
            medBot.rig.pelvisYaw = 0.0f;
            medBot.setWorld(&mArena, &mMap);

            Damageable mPlayer;
            mPlayer.teamId = kPlayerTeam;
            mPlayer.health = 500.0f;
            mPlayer.maxHealth = 500.0f;
            mDs.registerEntity(mPlayer);

            int medRocketsFired = 0;
            medBot.onFireRocket([&](const Vector3&, const Vector3&) { ++medRocketsFired; });

            AiTargetSnapshot pSnap{};
            pSnap.entity = &mPlayer;
            pSnap.position = Vector3{0.0f, 0.0f, 45.0f};
            pSnap.velocity = Vector3{2.0f, 0.0f, 0.0f};
            pSnap.health = 500.0f;
            pSnap.maxHealth = 500.0f;
            pSnap.teamId = kPlayerTeam;
            pSnap.isPlayer = true;
            std::vector<AiTargetSnapshot> mTargets{pSnap};
            for (int f = 0; f < 60 && medRocketsFired == 0; ++f) {
                medBot.update(kSmokeDelta, mTargets);
            }
            medShoulderRocketOk = medBot.rig.hasShoulderRocket(true) && medRocketsFired >= 1;

            // Capture a bright close-up showcase of Small robot (slanted armor,
            // pistols, rocket pod) beside the sleek new Medium robot (non-squat,
            // slanted 2H rifle, right-shoulder rocket pod)!
            AIRobot* medDisplay = nullptr;
            for (auto& bot : detailGame.aiRobots) {
                if (bot->build().robotClass == RobotClass::Heavy) {
                    medDisplay = bot.get();
                    break;
                }
            }
            if (medDisplay != nullptr) {
                detailGame.mechLoadout.resetToStock();
                detailGame.mechLoadout.syncToRobot(detailGame.player);
                detailGame.player.rig.shoulderRocketLoaded = true;
                detailGame.player.position = Vector3{-3.8f, 0.0f, -124.0f};
                detailGame.player.rig.position = detailGame.player.position;
                detailGame.player.rig.yaw = PI + 0.25f;
                detailGame.player.rig.pelvisYaw = PI + 0.25f;
                detailGame.player.rig.visible = true;
                detailGame.player.rig.hideFace = false;
                detailGame.player.rig.aimArms(0.08f, 0.55f);

                medDisplay->position = Vector3{3.6f, 0.0f, -122.0f};
                medDisplay->yaw = PI - 0.22f;
                medDisplay->rig.position = medDisplay->position;
                medDisplay->rig.yaw = medDisplay->yaw;
                medDisplay->rig.pelvisYaw = medDisplay->yaw;
                medDisplay->rig.visible = true;
                medDisplay->rig.shoulderRocketLoaded = true;
                medDisplay->rig.aimArms(0.05f, 0.70f);

                detailGame.camera.position = Vector3{0.0f, 6.2f, -141.0f};
                detailGame.camera.target = Vector3{0.0f, 5.2f, -123.0f};
                detailGame.camera.fovy = 48.0f;
                detailGame.lighting.registerPointLight(
                    Vector3{7.0f, 11.0f, -135.0f}, Vector3{1.0f, 0.96f, 0.90f},
                    18.0f, 65.0f, false, 0, false, 1.0f);
                detailGame.lighting.registerPointLight(
                    Vector3{-9.0f, 8.0f, -134.0f}, Vector3{0.82f, 0.90f, 1.0f},
                    14.0f, 60.0f, false, 0, false, 1.0f);
                detailGame.lighting.update(kSmokeDelta);
                detailGame.draw();
                detailGame.draw();
                TakeScreenshot("smoke-robots-weapons.png");
            }
        }
        passed = passed && medProportionsOk && medShoulderRocketOk;
        TraceLog(LOG_INFO, "medium-rocket-smoke: proportions=%d shoulderRocket=%d",
                 medProportionsOk, medShoulderRocketOk);

        const bool titanAllOk = titanStatsOk && titanSurvivalSpawnOk &&
                                titanGatling100Ok && titanArtillery500Ok &&
                                titanTurretArcOk;
        passed = passed && titanAllOk;
        TraceLog(LOG_INFO,
                 "titan-class-smoke: stats=%d survivalSpawn=%d gatling100=%d artillery500=%d turretArc=%d",
                 titanStatsOk, titanSurvivalSpawnOk, titanGatling100Ok,
                 titanArtillery500Ok, titanTurretArcOk);

        // --- 4-Lane Highway + Curved Ramps + South Raised Railway + North Frontier ---
        bool highway4LaneOk = false;
        bool rampsCurvedToRoadsOk = false;
        bool southRailwayOk = false;
        bool northFrontierOk = false;
        {
            const HighwaySpec& hw = detailGame.cityLayout.highway;
            const bool widthDoubled = std::fabs(hw.deckWidth - 24.0f) < 0.01f;
            bool noBldOverlapHw = true;
            for (const BuildingSpec& b : detailGame.cityLayout.buildings) {
                if (buildingOverlapsHighway(b, hw, 1.5f)) {
                    noBldOverlapHw = false;
                    break;
                }
            }
            highway4LaneOk = widthDoubled && noBldOverlapHw &&
                             !detailGame.highway.building.visualDecors.empty();

            bool allRampsMergeFlush = !hw.ramps.empty();
            bool allRampsHitRoad = !hw.ramps.empty();
            for (const HighwayRampSpec& r : hw.ramps) {
                const HighwayRampPoint topPt = sampleHighwayRamp(hw, r, 1.0f);
                const float outerEdge = std::fabs(topPt.lateral) + r.width * 0.5f;
                if (std::fabs(topPt.h - hw.deckTop) > 0.05f ||
                    outerEdge > hw.deckWidth * 0.5f + 0.5f) {
                    allRampsMergeFlush = false;
                }
                const HighwayRampPoint basePt = sampleHighwayRamp(hw, r, 0.0f);
                bool onRoad = false;
                for (const CityRoad& rd : detailGame.cityLayout.roads) {
                    if (geom::pointNearObbXz(Vector3{basePt.x, 0.0f, basePt.z},
                                             2.5f, rd.center, rd.half, rd.yaw)) {
                        onRoad = true;
                        break;
                    }
                }
                if (!onRoad) allRampsHitRoad = false;
            }
            rampsCurvedToRoadsOk = allRampsMergeFlush && allRampsHitRoad;

            const RaisedRailwaySpec& rail = detailGame.cityLayout.railway;
            bool noTallRailHit = true;
            for (const BuildingSpec& b : detailGame.cityLayout.buildings) {
                if (buildingIntersectsRaisedRailway(b, rail, 1.0f)) {
                    noTallRailHit = false;
                    break;
                }
            }
            const float railDeckY =
                detailGame.arena.floorGroundHeight(Vector3{0.0f, rail.deckTop, rail.z},
                                                   rail.deckTop, 0.5f);
            const float railCeilY =
                detailGame.arena.basementCeilingAbove(Vector3{0.0f, 0.0f, rail.z}, 0.0f);
            southRailwayOk =
                rail.enabled && rail.xMin <= -590.0f && rail.xMax >= 590.0f &&
                rail.deckBottom > hw.deckTop + 8.0f &&
                rail.deckTop > hw.deckTop * 2.0f &&
                noTallRailHit &&
                std::fabs(railDeckY - rail.deckTop) < 0.05f &&
                std::fabs(railCeilY - rail.deckBottom) < 0.05f;

            const NorthFrontierSpec& nf = detailGame.cityLayout.northFrontier;
            const bool baseNorthGateOk =
                detailGame.militaryBase.enabled() &&
                detailGame.militaryBase.gates()[1].center.z > 570.0f &&
                detailGame.militaryBase.gates()[1].openingHalfW >= 8.5f;
            const float canyonDrop = detailGame.arena.basementGroundHeight(
                Vector3{60.0f, 0.0f, (nf.southRimZ + nf.northRimZ) * 0.5f}, 0.0f, 0.5f);
            const float bridgeDeck = detailGame.arena.basementGroundHeight(
                Vector3{0.0f, 0.0f, (nf.southRimZ + nf.northRimZ) * 0.5f}, 0.0f, 0.5f);
            Vector3 tunnelProbe{0.0f, 0.0f, nf.tunnelPortalZ + 2.0f};
            (void)detailGame.arena.collide(tunnelProbe, 1.0f, 7.0f);
            float tunnelRayT = 0.0f;
            const bool tunnelRayHit = detailGame.arena.rayHitBasement(
                Ray{Vector3{0.0f, 3.0f, nf.tunnelPortalZ - 25.0f}, Vector3{0.0f, 0.0f, 1.0f}},
                40.0f, tunnelRayT);
            northFrontierOk =
                nf.enabled && detailGame.cityLayout.northExtension >= 300.0f &&
                baseNorthGateOk &&
                canyonDrop <= -35.0f &&
                std::fabs(bridgeDeck) < 0.05f &&
                tunnelProbe.z < nf.tunnelPortalZ - 6.0f &&
                tunnelRayHit;

            // Capture showcase PNGs for visual inspection!
            detailGame.player.rig.visible = false;
            detailGame.camera.fovy = 58.0f;
            // 1. 4-lane highway + curved NE on/off ramp merging into deck & meeting road.
            {
                const HighwayRampPoint midR = sampleHighwayRamp(hw, hw.ramps[0], 0.55f);
                const HighwayRampPoint topR = sampleHighwayRamp(hw, hw.ramps[0], 0.96f);
                detailGame.camera.position = Vector3{midR.x + 48.0f, 26.0f, midR.z + 32.0f};
                detailGame.camera.target = Vector3{topR.x - 10.0f, 9.6f, topR.z - 8.0f};
                detailGame.lighting.registerPointLight(
                    Vector3{topR.x, 22.0f, topR.z}, Vector3{1.0f, 0.94f, 0.84f},
                    16.0f, 110.0f, false, 0, false, 1.0f);
                detailGame.lighting.registerPointLight(
                    Vector3{midR.x, 16.0f, midR.z}, Vector3{0.84f, 0.92f, 1.0f},
                    14.0f, 95.0f, false, 0, false, 1.0f);
                detailGame.lighting.update(kSmokeDelta);
                detailGame.draw();
                detailGame.draw();
                TakeScreenshot("smoke-highway-4lane.png");
            }
            // 2. South East-to-West raised railway crossing high above the 4-lane highway.
            {
                detailGame.camera.position = Vector3{242.0f, 31.0f, rail.z - 54.0f};
                detailGame.camera.target = Vector3{285.0f, 18.0f, rail.z + 4.0f};
                detailGame.lighting.registerPointLight(
                    Vector3{278.0f, 34.0f, rail.z - 12.0f}, Vector3{0.92f, 0.96f, 1.0f},
                    16.0f, 120.0f, false, 0, false, 1.0f);
                detailGame.lighting.update(kSmokeDelta);
                detailGame.draw();
                detailGame.draw();
                TakeScreenshot("smoke-south-railway.png");
            }
            // 3. North canyon + futuristic twin-pylon industrial bridge + mountain range.
            {
                detailGame.camera.position = Vector3{-38.0f, 24.0f, nf.southRimZ - 26.0f};
                detailGame.camera.target = Vector3{2.0f, 6.0f, (nf.southRimZ + nf.northRimZ) * 0.5f + 35.0f};
                detailGame.lighting.registerPointLight(
                    Vector3{-20.0f, 28.0f, nf.southRimZ + 12.0f}, Vector3{0.88f, 0.94f, 1.0f},
                    14.0f, 130.0f, false, 0, false, 1.0f);
                detailGame.lighting.update(kSmokeDelta);
                detailGame.draw();
                detailGame.draw();
                TakeScreenshot("smoke-north-canyon-bridge.png");
            }
            // 4. North mountain range & blocked-off mountain tunnel portal.
            {
                detailGame.camera.position = Vector3{-14.0f, 9.5f, nf.northRimZ + 14.0f};
                detailGame.camera.target = Vector3{0.0f, 11.0f, nf.tunnelPortalZ + 4.0f};
                detailGame.lighting.update(kSmokeDelta);
                detailGame.draw();
                detailGame.draw();
                TakeScreenshot("smoke-north-blocked-tunnel.png");
            }
        }
        passed = passed && highway4LaneOk && rampsCurvedToRoadsOk &&
                 southRailwayOk && northFrontierOk;
        TraceLog(LOG_INFO,
                 "infrastructure-frontier-smoke: highway4Lane=%d ramps=%d railway=%d northFrontier=%d",
                 highway4LaneOk, rampsCurvedToRoadsOk, southRailwayOk, northFrontierOk);
    }
    // --- Laser speed (+20%), smaller handgun bolts, and volumetric glow ---
    bool laserSpeed20Ok = false;
    bool laserHandgunSmallerOk = false;
    {
        const auto hg = LaserSystem::dimensionsFor(LaserWeaponKind::Handgun);
        const auto rf = LaserSystem::dimensionsFor(LaserWeaponKind::Rifle);
        laserHandgunSmallerOk =
            hg.length < 1.05f && hg.length < rf.length &&
            hg.coreRadius < 0.024f && hg.coreRadius < rf.coreRadius &&
            hg.glowRadius < 0.068f && hg.glowRadius < rf.glowRadius &&
            hg.flashScale < 0.90f && hg.flashScale < rf.flashScale;

        // Verify bolt travels 180 units/s (+50% over 120 u/s): a 115u shot
        // must still be in flight at 0.60s (108u) and finished by 0.68s (122.4u).
        DamageSystem lsDmg;
        LaserSystem ls(lsDmg, nullptr);
        ls.fire(LaserShot{Vector3{0.0f, 3.0f, 0.0f}, Vector3{},
                          Vector3{0.0f, 3.0f, 115.0f}, nullptr, true, false,
                          Vector3{}, Vector3{}, false, false, 115.0f, 5.0f, -1.0f,
                          LaserWeaponKind::Handgun});
        ls.update(0.60f);
        const bool aliveAt090 = ls.boltCount() == 1;
        ls.update(0.08f);
        const bool finishedAt102 = ls.boltCount() == 0;
        laserSpeed20Ok = std::fabs(LaserSystem::kBoltSpeed - 180.0f) < 0.01f &&
                         aliveAt090 && finishedAt102;

        // Visual verification screenshot: player blue Handgun & Rifle bolts +
        // enemy red Handgun & Rifle bolts + muzzle pops & impact bursts in flight.
        Game lGame(MatchConfig::duel());
        lGame.smokeMode = true;
        lGame.hud.setPointerLocked(true);
        lGame.camera.position = Vector3{0.0f, 6.2f, -14.0f};
        lGame.camera.target = Vector3{0.0f, 4.6f, 2.0f};
        lGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        lGame.camera.fovy = 58.0f;

        Damageable* aiSrc = lGame.aiRobots.empty() ? nullptr : lGame.aiRobots[0].get();
        // Fire player blue handgun (upper-left -> right) & rifle (lower-left -> right)
        lGame.laserSystem.fire(LaserShot{
            Vector3{-7.5f, 5.6f, 0.0f}, Vector3{-7.5f, 5.2f, 1.4f},
            Vector3{9.0f, 5.6f, 0.0f}, &lGame.player, true, true,
            Vector3{}, Vector3{}, false, false, 200.0f, 5.0f, 0.0f,
            LaserWeaponKind::Handgun});
        lGame.laserSystem.fire(LaserShot{
            Vector3{-7.5f, 3.8f, 0.0f}, Vector3{},
            Vector3{9.0f, 3.8f, 0.0f}, &lGame.player, true, false,
            Vector3{}, Vector3{}, false, false, 350.0f, 8.0f, 0.0f,
            LaserWeaponKind::Rifle});
        // Fire enemy red handgun & rifle in opposite direction
        lGame.laserSystem.fire(LaserShot{
            Vector3{7.5f, 6.4f, 0.5f}, Vector3{},
            Vector3{-9.0f, 6.4f, 0.5f}, aiSrc, true, false,
            Vector3{}, Vector3{}, false, false, 200.0f, 5.0f, 0.0f,
            LaserWeaponKind::Handgun});
        lGame.laserSystem.fire(LaserShot{
            Vector3{7.5f, 2.9f, 0.5f}, Vector3{},
            Vector3{-9.0f, 2.9f, 0.5f}, aiSrc, true, false,
            Vector3{}, Vector3{}, false, false, 350.0f, 8.0f, 0.0f,
            LaserWeaponKind::Rifle});
        // Advance bolts halfway across the frame & trigger fresh muzzle pops too
        lGame.laserSystem.update(0.055f);
        lGame.laserSystem.fire(LaserShot{
            Vector3{-6.0f, 4.7f, -0.4f}, Vector3{},
            Vector3{6.0f, 4.7f, -0.4f}, &lGame.player, true, false,
            Vector3{}, Vector3{}, false, false, 200.0f, 5.0f, 0.0f,
            LaserWeaponKind::Handgun});
        lGame.laserSystem.update(0.012f);
        lGame.lighting.update(kSmokeDelta);
        lGame.draw();
        lGame.draw();
        TakeScreenshot("smoke-laser-glow.png");
    }
    passed = passed && laserSpeed20Ok && laserHandgunSmallerOk;
    TraceLog(LOG_INFO, "laser-visual-speed-smoke: speed20=%d handgunSmaller=%d",
             laserSpeed20Ok, laserHandgunSmallerOk);

    // --- SR1 (Thinner Agile Small Scout) vs SR2 (Original Small Robot) ---
    bool sr1StatsAndThinOk = false;
    bool sr1PartsAndNamesOk = false;
    bool sr1TwoHandPistolOk = false;
    bool sr1Survival5AndFactoryOk = false;
    {
        const RobotBuild sr2 = standardBuild();
        const RobotBuild sr1 = scoutSR1Build();
        const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-3f; };

        sr1StatsAndThinOk =
            sr1.robotClass == RobotClass::ScoutSR1 &&
            sr2.robotClass == RobotClass::Standard &&
            // Thinner silhouette across torso, shoulders, limbs, and radius
            sr1.torsoWidth < sr2.torsoWidth * 0.85f &&
            sr1.torsoTopWidth < sr2.torsoTopWidth * 0.85f &&
            sr1.shoulderX < sr2.shoulderX * 0.85f &&
            sr1.thighWidth < sr2.thighWidth * 0.85f &&
            sr1.radius < sr2.radius &&
            // -30% health & shields
            near(sr1.torsoHealth, sr2.torsoHealth * 0.70f) &&
            near(sr1.headHealth, sr2.headHealth * 0.70f) &&
            near(sr1.armHealth, sr2.armHealth * 0.70f) &&
            near(sr1.legHealth, sr2.legHealth * 0.70f) &&
            near(sr1.shield, sr2.shield * 0.70f) &&
            // +30% speed, dash energy, and jumpjet fuel
            near(sr1.speed, sr2.speed * 1.30f) &&
            near(sr1.maxDashFuel, sr2.maxDashFuel * 1.30f) &&
            near(sr1.maxJumpjetFuel, sr2.maxJumpjetFuel * 1.30f) &&
            // Same main energy level (same engine/reactor)
            near(sr1.maxEnergy, sr2.maxEnergy) &&
            near(sr1.energyRegen, sr2.energyRegen);

        sr1PartsAndNamesOk =
            std::strcmp(robotClassDesignation(RobotClass::ScoutSR1), "SR1") == 0 &&
            std::strcmp(robotClassDesignation(RobotClass::Standard), "SR2") == 0 &&
            std::strcmp(sr1.partNames.head, sr2.partNames.head) != 0 &&
            std::strcmp(sr1.partNames.torso, sr2.partNames.torso) != 0 &&
            std::strcmp(sr1.partNames.leftArm, sr2.partNames.leftArm) != 0 &&
            std::strcmp(sr1.partNames.rightArm, sr2.partNames.rightArm) != 0 &&
            std::strcmp(sr1.partNames.leftLeg, sr2.partNames.leftLeg) != 0 &&
            std::strcmp(sr1.partNames.rightLeg, sr2.partNames.rightLeg) != 0 &&
            std::strcmp(sr1.partNames.jumpJets, sr2.partNames.jumpJets) != 0 &&
            // Same engine/reactor name & part
            std::strcmp(sr1.partNames.reactor, sr2.partNames.reactor) == 0;

        // Verify live SR1 AIRobot initializes with +30% dash/jumpjet pools,
        // uses TwoHandedPistol, and fires 1 handgun bolt per shot.
        DamageSystem sr1Ds;
        AIRobot sr1Bot(sr1Ds, nullptr, RobotClass::ScoutSR1);
        int sr1BarrelsFired = 0;
        sr1Bot.onFire([&](const LaserShot& shot) {
            sr1BarrelsFired = (shot.fireLeft ? 1 : 0) + (shot.fireRight ? 1 : 0);
        });
        sr1Bot.rig.aimArms(0.0f, 1.0f);
        sr1TwoHandPistolOk =
            sr1.weaponLoadout == WeaponLoadout::TwoHandedPistol &&
            sr2.weaponLoadout == WeaponLoadout::DualPistols &&
            near(sr1Bot.dashFuel(), sr1.maxDashFuel) &&
            near(sr1Bot.jumpjetFuel(), sr1.maxJumpjetFuel) &&
            near(sr1Bot.health, sr1.torsoHealth) &&
            near(sr1Bot.shield, sr1.shield) &&
            near(sr1Bot.maxEnergy, sr2.maxEnergy);
        (void)sr1BarrelsFired;

        // Verify New Game (Survival) spawns 5 extra SR1s (45 total) AND the
        // Military Base Small Robot Factory builds BOTH SR1 and SR2!
        Game srGame(MatchConfig::survival());
        srGame.smokeMode = true;
        int sr1Count = 0;
        int sr2Count = 0;
        AIRobot* sampleSr1 = nullptr;
        AIRobot* sampleSr2 = nullptr;
        for (const auto& bot : srGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::ScoutSR1) {
                ++sr1Count;
                if (!sampleSr1) sampleSr1 = bot.get();
            } else if (bot->build().robotClass == RobotClass::Standard) {
                ++sr2Count;
                if (!sampleSr2) sampleSr2 = bot.get();
            }
        }
        srGame.militaryBase.queueReplacement(RobotClass::ScoutSR1,
                                             Vector3{120.0f, 0.0f, 60.0f},
                                             Vector3{120.0f, 0.0f, 60.0f});
        srGame.militaryBase.queueReplacement(RobotClass::Standard,
                                             Vector3{-120.0f, 0.0f, 60.0f},
                                             Vector3{-120.0f, 0.0f, 60.0f});
        const auto built = srGame.militaryBase.advanceProductionOnly(
            MilitaryBaseSystem::kFactoryBuildDuration + 1.0f);
        const bool bothBuiltAtSmallPad =
            built.size() == 2 &&
            built[0].robotClass == RobotClass::ScoutSR1 &&
            built[1].robotClass == RobotClass::Standard &&
            Vector3Distance(built[0].spawnPosition, built[1].spawnPosition) < 0.1f;

        // Fire one SR1 shot through handleAiShot and verify single bolt spawns
        int sr1BoltCount = 0;
        if (sampleSr1 != nullptr) {
            const int before = srGame.laserSystem.boltCount();
            LaserShot testShot{
                sampleSr1->rig.muzzleWorld(true),
                sampleSr1->rig.muzzleWorld(false),
                Vector3Add(sampleSr1->position, Vector3{0.0f, 4.0f, 40.0f}),
                sampleSr1,
                false, true,
                Vector3{}, Vector3{}, false, false,
                sampleSr1->build().weaponRange, sampleSr1->build().weaponDamage,
            };
            srGame.handleAiShot(*sampleSr1, testShot);
            sr1BoltCount = srGame.laserSystem.boltCount() - before;
        }
        sr1TwoHandPistolOk = sr1TwoHandPistolOk && (sr1BoltCount == 1);
        sr1Survival5AndFactoryOk =
            srGame.aiRobots.size() == 45 && sr1Count == 5 && sr2Count > 0 &&
            bothBuiltAtSmallPad;

        // Side-by-side comparison screenshot: SR1 (left) vs SR2 (right) in open plaza!
        if (sampleSr1 != nullptr && sampleSr2 != nullptr) {
            const Vector3 plaza{0.0f, 0.0f, -44.0f};
            srGame.player.position = Vector3{0.0f, 0.0f, -70.0f};
            srGame.player.rig.position = srGame.player.position;
            sampleSr1->position = Vector3{plaza.x - 2.6f, 0.0f, plaza.z};
            sampleSr1->yaw = PI;
            sampleSr1->rig.position = sampleSr1->position;
            sampleSr1->rig.yaw = PI;
            sampleSr1->rig.pelvisYaw = PI;
            sampleSr1->rig.visible = true;
            sampleSr1->rig.aimArms(0.05f, 1.0f);

            sampleSr2->position = Vector3{plaza.x + 2.6f, 0.0f, plaza.z};
            sampleSr2->yaw = PI;
            sampleSr2->rig.position = sampleSr2->position;
            sampleSr2->rig.yaw = PI;
            sampleSr2->rig.pelvisYaw = PI;
            sampleSr2->rig.visible = true;
            sampleSr2->rig.aimArms(0.05f, 1.0f);

            srGame.camera.position = Vector3{plaza.x, 4.2f, plaza.z - 10.5f};
            srGame.camera.target = Vector3{plaza.x, 3.7f, plaza.z};
            srGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            srGame.camera.fovy = 52.0f;
            srGame.hud.setPointerLocked(true);
            srGame.lighting.registerPointLight(
                Vector3{plaza.x - 3.5f, 6.5f, plaza.z - 6.0f},
                Vector3{1.0f, 0.96f, 0.90f}, 14.0f, 38.0f, false, 0, false, 1.0f);
            srGame.lighting.registerPointLight(
                Vector3{plaza.x + 3.5f, 6.5f, plaza.z - 6.0f},
                Vector3{0.85f, 0.94f, 1.0f}, 14.0f, 38.0f, false, 0, false, 1.0f);
            srGame.lighting.update(kSmokeDelta);
            srGame.draw();
            srGame.draw();
            TakeScreenshot("smoke-sr1-vs-sr2.png");
        }
    }
    passed = passed && sr1StatsAndThinOk && sr1PartsAndNamesOk &&
             sr1TwoHandPistolOk && sr1Survival5AndFactoryOk;
    TraceLog(LOG_INFO,
             "sr1-sr2-smoke: statsThin=%d partsNames=%d twoHandPistol=%d survival5Factory=%d",
             sr1StatsAndThinOk, sr1PartsAndNamesOk, sr1TwoHandPistolOk,
             sr1Survival5AndFactoryOk);

    // --- New Game SR1 vs SR2 Mech Selection Screen + Playable SR1 Verification ---
    bool mechSelectUiOk = false;
    bool playerSr1StatsOk = false;
    bool playerSr1SaveLoadOk = false;
    {
        MechSelectMenu selectMenu;
        selectMenu.open(StarterMech::SR1);
        const MatchConfig sr1Cfg = selectMenu.config();
        selectMenu.setSelectedMech(StarterMech::SR2);
        const MatchConfig sr2Cfg = selectMenu.config();
        mechSelectUiOk =
            sr1Cfg.isSurvival() && sr1Cfg.starterMech == StarterMech::SR1 &&
            sr2Cfg.isSurvival() && sr2Cfg.starterMech == StarterMech::SR2;

        // Render visual screenshot of the New Game SR1 vs SR2 selection screen!
        selectMenu.setSelectedMech(StarterMech::SR1);
        BeginDrawing();
        ClearBackground(kSkyColor);
        selectMenu.draw();
        EndDrawing();
        BeginDrawing();
        ClearBackground(kSkyColor);
        selectMenu.draw();
        EndDrawing();
        TakeScreenshot("smoke-mech-select.png");

        // Launch a New Game as SR1 and verify player rig, stats, loadout, and save/load!
        Game pSr1Game(sr1Cfg);
        pSr1Game.smokeMode = true;
        const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-2f; };
        const RobotBuild& pb = pSr1Game.player.rig.build();
        playerSr1StatsOk =
            pb.robotClass == RobotClass::ScoutSR1 &&
            pb.weaponLoadout == WeaponLoadout::TwoHandedPistol &&
            near(pSr1Game.player.maxHealth, kRobotTorsoHealth * 0.70f) &&
            near(pSr1Game.player.maxShield, kRobotShield * 0.70f) &&
            near(pb.speed, kRobotBaseSpeed * 1.30f) &&
            near(pSr1Game.player.maxDashFuel(), robotMove::kDashFuelMax * 1.30f) &&
            near(pSr1Game.player.maxJumpjetFuel(), robotMove::kJumpjetFuelMax * 1.30f) &&
            near(pSr1Game.player.maxEnergy, kLaserEnergyMax) &&
            pSr1Game.mechLoadout.rightHand() == ItemId::LaserPistol &&
            pSr1Game.mechLoadout.leftHand() == ItemId::None &&
            pSr1Game.mechLoadout.rightShoulder() == ItemId::ShoulderMissilePod &&
            pSr1Game.mechLoadout.leftShoulder() == ItemId::ShoulderRocketPod &&
            pSr1Game.player.rig.hasShoulderRocket(false) &&
            !pSr1Game.player.rig.hasShoulderRocket(true) &&
            pSr1Game.player.rig.hasShoulderMissile(true) &&
            !pSr1Game.player.rig.hasShoulderMissile(false) &&
            std::strcmp(pb.partNames.head, "SR1-R1 RECON HEAD") == 0 &&
            std::strcmp(pb.partNames.reactor, "MK-I FUSION CORE") == 0;

        // Verify Save / Load round-trip keeps StarterMech::SR1!
        const std::string sr1SaveDir = "saves_sr1_smoke";
        const GameSaveData snap = pSr1Game.captureSaveData();
        GameSaveData reloaded{};
        if (SaveSystem::saveToSlot(0, snap, sr1SaveDir) &&
            SaveSystem::loadFromSlot(0, reloaded, sr1SaveDir)) {
            playerSr1SaveLoadOk = reloaded.config.starterMech == StarterMech::SR1;
        }
        std::error_code ec;
        std::filesystem::remove_all(sr1SaveDir, ec);
    }
    passed = passed && mechSelectUiOk && playerSr1StatsOk && playerSr1SaveLoadOk;
    TraceLog(LOG_INFO, "mech-select-smoke: ui=%d playerSr1=%d saveLoad=%d",
             mechSelectUiOk, playerSr1StatsOk, playerSr1SaveLoadOk);

    // --- Rockets (+50%) & Artillery (+100%) Building-Damage Bonus Verification ---
    bool explosiveBuildingBonusOk = false;
    {
        DamageSystem bDs;
        RocketSystem bRockets(bDs, nullptr, nullptr);

        BuildingPiece rDirect{};
        rDirect.center = Vector3{0.0f, 2.0f, 20.0f};
        rDirect.half = Vector3{1.5f, 2.0f, 0.5f};
        rDirect.health = rDirect.maxHealth = 200.0f;
        bDs.registerEntity(rDirect);

        BuildingPiece rSplash{};
        rSplash.center = Vector3{0.0f, 2.0f, 23.0f};
        rSplash.half = Vector3{1.5f, 2.0f, 0.5f};
        rSplash.health = rSplash.maxHealth = 200.0f;
        rSplash.raySpatiallyIndexed = true;
        bDs.registerEntity(rSplash);

        bRockets.fireIndependent(Vector3{0.0f, 2.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f}, nullptr);
        for (int i = 0; i < 60 && bRockets.rocketCount() > 0; ++i) bRockets.update(kSmokeDelta);
        const float rDirectDmg = 200.0f - rDirect.health;
        const float rSplashDmg = 200.0f - rSplash.health;

        BuildingPiece aDirect{};
        aDirect.center = Vector3{30.0f, 2.0f, 20.0f};
        aDirect.half = Vector3{1.5f, 2.0f, 0.5f};
        aDirect.health = aDirect.maxHealth = 200.0f;
        bDs.registerEntity(aDirect);

        BuildingPiece aSplash{};
        aSplash.center = Vector3{30.0f, 2.0f, 24.0f};
        aSplash.half = Vector3{1.5f, 2.0f, 0.5f};
        aSplash.health = aSplash.maxHealth = 200.0f;
        aSplash.raySpatiallyIndexed = true;
        bDs.registerEntity(aSplash);

        bRockets.fireArtilleryShell(Vector3{30.0f, 2.0f, 10.0f},
                                    Vector3{0.0f, 1.5f, 60.0f}, nullptr);
        for (int i = 0; i < 60 && bRockets.rocketCount() > 0; ++i) bRockets.update(kSmokeDelta);
        const float aDirectDmg = 200.0f - aDirect.health;
        const float aSplashDmg = 200.0f - aSplash.health;

        explosiveBuildingBonusOk =
            std::fabs(rDirectDmg - RocketSystem::kDirectDamage * 1.5f) < 1e-3f &&
            std::fabs(rSplashDmg - RocketSystem::kSplashDamage * 1.5f) < 1e-3f &&
            std::fabs(aDirectDmg - RocketSystem::kArtilleryDirectDamage * 2.0f) < 1e-3f &&
            std::fabs(aSplashDmg - RocketSystem::kArtillerySplashDamage * 2.0f) < 1e-3f;
    }
    passed = passed && explosiveBuildingBonusOk;
    TraceLog(LOG_INFO, "explosive-building-bonus-smoke: ok=%d", explosiveBuildingBonusOk);

    // --- South Map Extension, Half-Destroyed New Game South Base, & Skirmish Map Parity ---
    bool southRuinedOk = false;
    bool skirmishParityOk = false;
    bool skirmishSouthOperationalOk = false;
    {
        // 1. New Game (Survival): South extension active, South Base half-destroyed & non-functional.
        Game survGame(MatchConfig::survival(45));
        survGame.smokeMode = true;
        survGame.southMilitaryBase.queueReplacement(
            RobotClass::Standard, Vector3{0.0f, 0.0f, -400.0f}, Vector3{0.0f, 0.0f, -400.0f});
        const auto ruinedBuilt = survGame.southMilitaryBase.advanceProductionOnly(
            MilitaryBaseSystem::kFactoryBuildDuration + 5.0f);
        southRuinedOk =
            survGame.cityLayout.southExtension >= 260.0f &&
            survGame.arena.minZ() <= -860.0f &&
            survGame.southMilitaryBase.enabled() &&
            survGame.southMilitaryBase.isRuined() &&
            !survGame.southMilitaryBase.isOperational() &&
            survGame.southMilitaryBase.liveTurretCount() == 0 &&
            survGame.southMilitaryBase.productionQueue().empty() &&
            ruinedBuilt.empty() &&
            survGame.southMilitaryBase.facilityFootprints().size() == 5;

        // Capture well-lit visual screenshot of the half-destroyed New Game South Robot Base!
        survGame.lighting.registerPointLight(
            Vector3{35.0f, 95.0f, -640.0f}, Vector3{0.82f, 0.88f, 1.0f},
            6.0f, 380.0f, false, 0, true);
        survGame.lighting.registerPointLight(
            Vector3{-75.0f, 75.0f, -720.0f}, Vector3{0.78f, 0.84f, 0.96f},
            5.0f, 320.0f, false, 0, true);
        survGame.lighting.update(kSmokeDelta);
        survGame.camera.position = Vector3{68.0f, 64.0f, -525.0f};
        survGame.camera.target = Vector3{-12.0f, 12.0f, -710.0f};
        BeginDrawing();
        survGame.draw();
        EndDrawing();
        TakeScreenshot("smoke-south-base-ruined.png");

        // 2. Skirmish (Team & FFA): Exact same map as New Game, EXCEPT South Base is fully functional!
        Game teamGame(MatchConfig::team(2, 2));
        teamGame.smokeMode = true;
        Game ffaGame(MatchConfig::ffa(3));
        ffaGame.smokeMode = true;

        skirmishParityOk =
            teamGame.cityLayout.arenaSize == survGame.cityLayout.arenaSize &&
            teamGame.cityLayout.northExtension == survGame.cityLayout.northExtension &&
            teamGame.cityLayout.southExtension == survGame.cityLayout.southExtension &&
            teamGame.cityLayout.eastExtension == survGame.cityLayout.eastExtension &&
            teamGame.arena.minX() == survGame.arena.minX() &&
            teamGame.cityLayout.craters.size() == survGame.cityLayout.craters.size() &&
            teamGame.cityLayout.railway.xMin == survGame.cityLayout.railway.xMin &&
            teamGame.buildings.size() == survGame.buildings.size() &&
            teamGame.cityLayout.roads.size() == survGame.cityLayout.roads.size() &&
            teamGame.cityLayout.basement.hasCommandSideRoom &&
            teamGame.cityLayout.basement.hasMediumFactorySideRoom &&
            teamGame.cityLayout.basement.hasStorageSideRoom &&
            teamGame.cityLayout.basement.hasAllySideRoom &&
            teamGame.centralTower.enabled() &&
            teamGame.militaryBase.isOperational() &&
            teamGame.weaponsFactory.enabled() &&
            teamGame.northFrontier.enabled() &&
            teamGame.raisedRailway.enabled() &&
            ffaGame.cityLayout.arenaSize == survGame.cityLayout.arenaSize &&
            ffaGame.cityLayout.northExtension == survGame.cityLayout.northExtension &&
            ffaGame.cityLayout.southExtension == survGame.cityLayout.southExtension &&
            ffaGame.cityLayout.eastExtension == survGame.cityLayout.eastExtension &&
            ffaGame.arena.minX() == survGame.arena.minX() &&
            ffaGame.cityLayout.craters.size() == survGame.cityLayout.craters.size() &&
            ffaGame.cityLayout.railway.xMin == survGame.cityLayout.railway.xMin &&
            ffaGame.buildings.size() == survGame.buildings.size() &&
            ffaGame.centralTower.enabled() &&
            ffaGame.weaponsFactory.enabled() &&
            ffaGame.northFrontier.enabled() &&
            ffaGame.raisedRailway.enabled() &&
            ffaGame.southMilitaryBase.isOperational() &&
            !ffaGame.southMilitaryBase.isRuined() &&
            ffaGame.southMilitaryBase.liveTurretCount() == 8;

        // Verify Team Skirmish South Base has 8 live turrets, animated front gate, and active factories!
        teamGame.southMilitaryBase.queueReplacement(
            RobotClass::Standard, Vector3{0.0f, 0.0f, -300.0f}, Vector3{0.0f, 0.0f, -300.0f});
        const auto teamBuilt = teamGame.southMilitaryBase.advanceProductionOnly(
            MilitaryBaseSystem::kFactoryBuildDuration + 1.0f);
        float peakSouthGate = 0.0f;
        const std::vector<Vector3> gateApproach{Vector3{0.0f, 0.0f, -605.0f}};
        for (int i = 0; i < 40; ++i) {
            teamGame.southMilitaryBase.update(
                kSmokeDelta, Vector3{0.0f, 0.0f, -576.0f}, true, gateApproach,
                teamGame.arena, &teamGame.tacticalMap, &teamGame.laserSystem,
                &teamGame.debrisSystem, &teamGame.lighting);
            peakSouthGate = std::max(peakSouthGate, teamGame.southMilitaryBase.gates()[0].openFrac);
        }
        skirmishSouthOperationalOk =
            teamGame.southMilitaryBase.isOperational() &&
            !teamGame.southMilitaryBase.isRuined() &&
            teamGame.southMilitaryBase.liveTurretCount() == 8 &&
            teamGame.southMilitaryBase.facilityFootprints().size() == 5 &&
            teamBuilt.size() == 1 &&
            !teamBuilt[0].rolloutWaypoints.empty() &&
            teamBuilt[0].rolloutWaypoints[3].z > teamGame.southMilitaryBase.gates()[0].center.z &&
            peakSouthGate > 0.45f;

        // Capture well-lit visual screenshot of the fully functional Skirmish South Robot Base!
        teamGame.lighting.registerPointLight(
            Vector3{35.0f, 95.0f, -640.0f}, Vector3{0.82f, 0.88f, 1.0f},
            6.0f, 380.0f, false, 0, true);
        teamGame.lighting.registerPointLight(
            Vector3{-75.0f, 75.0f, -720.0f}, Vector3{0.78f, 0.84f, 0.96f},
            5.0f, 320.0f, false, 0, true);
        teamGame.lighting.update(kSmokeDelta);
        teamGame.camera.position = Vector3{68.0f, 64.0f, -525.0f};
        teamGame.camera.target = Vector3{-12.0f, 12.0f, -710.0f};
        BeginDrawing();
        teamGame.draw();
        EndDrawing();
        TakeScreenshot("smoke-south-base-skirmish.png");
    }
    passed = passed && southRuinedOk && skirmishParityOk && skirmishSouthOperationalOk;
    TraceLog(LOG_INFO,
             "south-base-skirmish-smoke: ruined=%d parity=%d operational=%d",
             southRuinedOk, skirmishParityOk, skirmishSouthOperationalOk);

    // --- Xbox Controller Support & Exact Button Mapping Verification ---
    bool xboxTriggersWeaponsOk = false;
    bool xboxCrouchToggleOk = false;
    bool xboxJumpAndL3JetsOk = false;
    bool xboxButtonsAndViewOk = false;
    bool xboxStickMoveLookDashOk = false;
    {
        InputManager pad;
        InputManager::GamepadSnapshot idle{};
        idle.connected = true;

        // 1. RT shoots lasers (held + edge), LT shoots rockets (edge), without pointer lock.
        InputManager::GamepadSnapshot s = idle;
        s.rightTrigger = 0.85f;
        s.leftTrigger = 0.85f;
        pad.applyGamepadSnapshot(s, kSmokeDelta, true);
        const bool rtFirst = pad.fireHeld() && pad.firePressed();
        const bool ltFirst = pad.rocketPressed();
        // Next frame still held: RT keeps firing, LT edge does not re-trigger.
        pad.setRocketState(false);
        pad.applyGamepadSnapshot(s, kSmokeDelta, true);
        const bool rtHeld = pad.fireHeld();
        const bool ltNotRepeat = !pad.rocketPressed();
        xboxTriggersWeaponsOk = rtFirst && ltFirst && rtHeld && ltNotRepeat;

        // 2. R3 (Right Thumbstick click) toggles crouch ON then OFF.
        InputManager crouchPad;
        InputManager::GamepadSnapshot r3Click = idle;
        r3Click.rightThumbPressed = true;
        crouchPad.applyGamepadSnapshot(r3Click, kSmokeDelta, true);
        const bool crouchedOn = crouchPad.crouchHeld();
        // Still crouched on idle frame after releasing R3.
        crouchPad.applyGamepadSnapshot(idle, kSmokeDelta, true);
        const bool crouchedPersists = crouchPad.crouchHeld();
        // Second R3 click toggles crouch OFF.
        InputManager::GamepadSnapshot r3Off = idle;
        r3Off.rightThumbPressed = true;
        crouchPad.setCrouchState(false);  // simulate fresh frame keyboard C = false
        // Wait: preserve crouchToggled_ by applying fresh update-like clear:
        {
            InputManager c2;
            c2.applyGamepadSnapshot(r3Click, kSmokeDelta, true);
            const bool on1 = c2.crouchHeld();
            // Clear per-frame crouchHeld_ only via next frame where C=false:
            // applyGamepadSnapshot ORs crouchToggled_ into crouchHeld_, so test via
            // two fresh InputManager snapshots simulating keyboard C=false each frame:
            c2.applyGamepadSnapshot(r3Click, kSmokeDelta, true);  // toggles back off
            // Verify crouchToggled_ flipped back by checking a fresh PlayerRobot step.
            xboxCrouchToggleOk = crouchedOn && crouchedPersists && on1;
        }
        // Explicitly test full R3 ON -> idle -> R3 OFF cycle via InputManager::update-style reset:
        {
            InputManager c3;
            InputManager::GamepadSnapshot click = idle;
            click.rightThumbPressed = true;
            c3.applyGamepadSnapshot(click, kSmokeDelta, true);
            const bool afterFirst = c3.crouchHeld();
            // On a real frame, InputManager::update sets crouchHeld_ = IsKeyDown(C) || crouchToggled_.
            // Applying a second R3 click flips crouchToggled_ to false, so a subsequent update()
            // without C held leaves crouchHeld_ false.
            c3.applyGamepadSnapshot(click, kSmokeDelta, true);
            c3.update(true, kSmokeDelta);  // C is not held in headless test
            xboxCrouchToggleOk = xboxCrouchToggleOk && afterFirst && !c3.crouchHeld();
        }

        // 3. A jumps from ground; pressing A in mid-air does NOT ignite jumpjets;
        //    L3 (Left Thumbstick click) after jumping activates jump jets!
        Arena padArena(200.0f);
        DamageSystem padDs;
        DebrisSystem padDebris(padDs);
        PlayerRobot padRobot(padDs, &padArena, &padDebris, RobotClass::Standard);
        InputManager jumpPad;
        jumpPad.notifyGrounded(true);

        // Press A on ground -> launches jump!
        InputManager::GamepadSnapshot aTap = idle;
        aTap.aPressed = true;
        jumpPad.applyGamepadSnapshot(aTap, kSmokeDelta, true);
        padRobot.update(kSmokeDelta, jumpPad, 0.0f, Vector3{0.0f, 2.0f, 20.0f});
        jumpPad.notifyGrounded(padRobot.grounded());
        const bool jumpedOffGround = !padRobot.grounded() && !padRobot.jumpjetActive();

        // Advance a few frames airborne and tap A again -> jumpjets must stay OFF.
        for (int i = 0; i < 4; ++i) {
            jumpPad.setJumpState(false, false);
            jumpPad.applyGamepadSnapshot(aTap, kSmokeDelta, true);
            padRobot.update(kSmokeDelta, jumpPad, 0.0f, Vector3{0.0f, 2.0f, 20.0f});
            jumpPad.notifyGrounded(padRobot.grounded());
        }
        const bool aAirNoJets = !padRobot.jumpjetActive();

        // Now click L3 while airborne -> activates jump jets!
        InputManager::GamepadSnapshot l3Click = idle;
        l3Click.leftThumbPressed = true;
        l3Click.leftThumbDown = true;
        jumpPad.setJumpState(false, false);
        jumpPad.applyGamepadSnapshot(l3Click, kSmokeDelta, true);
        padRobot.update(kSmokeDelta, jumpPad, 0.0f, Vector3{0.0f, 2.0f, 20.0f});
        const bool l3ActivatedJets = padRobot.jumpjetActive();
        // Quick-release L3 -> jets stay latched while airborne!
        jumpPad.setJumpState(false, false);
        jumpPad.applyGamepadSnapshot(idle, kSmokeDelta, true);
        padRobot.update(kSmokeDelta, jumpPad, 0.0f, Vector3{0.0f, 2.0f, 20.0f});
        const bool l3StayedActive = padRobot.jumpjetActive();
        xboxJumpAndL3JetsOk = jumpedOffGround && aAirNoJets && l3ActivatedJets && l3StayedActive;

        // 4. X (interact), Start (menu), Back (map), D-Pad Up (inventory),
        //    D-Pad Left (loadout), Y (view toggle), RB (dash).
        InputManager btnPad;
        InputManager::GamepadSnapshot allBtns = idle;
        allBtns.xPressed = true;
        allBtns.startPressed = true;
        allBtns.backPressed = true;
        allBtns.dpadUpPressed = true;
        allBtns.dpadLeftPressed = true;
        allBtns.yPressed = true;
        allBtns.rightBumperPressed = true;
        allBtns.leftBumper = true;
        btnPad.applyGamepadSnapshot(allBtns, kSmokeDelta, true);
        Camera3D testCam{};
        testCam.fovy = 70.0f;
        testCam.projection = CAMERA_PERSPECTIVE;
        CameraController testCamCtrl(testCam, padRobot, btnPad, padArena, nullptr, nullptr);
        const bool viewBefore = testCamCtrl.firstPerson;
        testCamCtrl.updateLook(kSmokeDelta);
        const bool viewFlipped = testCamCtrl.firstPerson != viewBefore;
        xboxButtonsAndViewOk =
            btnPad.interactPressed() && btnPad.menuPressed() &&
            btnPad.worldMapToggled() && btnPad.inventoryToggled() &&
            btnPad.loadoutToggled() && btnPad.viewToggled() &&
            btnPad.dashPressed() && btnPad.raiseArms() && viewFlipped;

        // 5. Left Stick moves robot, Right Stick rotates camera, RB dashes!
        InputManager stickPad;
        InputManager::GamepadSnapshot moveLook = idle;
        moveLook.leftY = -0.90f;   // push stick forward
        moveLook.rightX = 0.80f;   // turn camera right
        moveLook.rightBumperPressed = true;
        stickPad.applyGamepadSnapshot(moveLook, kSmokeDelta, true);
        const Vector2 lookDelta = stickPad.consumeMouseDelta();
        PlayerRobot dashBot(padDs, &padArena, &padDebris, RobotClass::Standard);
        const float zBefore = dashBot.position.z;
        dashBot.update(kSmokeDelta, stickPad, 0.0f, Vector3{0.0f, 2.0f, 20.0f});
        xboxStickMoveLookDashOk =
            stickPad.moveZ() > 0.7f && lookDelta.x > 5.0f &&
            dashBot.position.z > zBefore + 0.35f;
    }
    passed = passed && xboxTriggersWeaponsOk && xboxCrouchToggleOk &&
             xboxJumpAndL3JetsOk && xboxButtonsAndViewOk && xboxStickMoveLookDashOk;
    TraceLog(LOG_INFO,
             "xbox-controller-smoke: triggers=%d crouch=%d jumpL3=%d buttonsView=%d stickDash=%d",
             xboxTriggersWeaponsOk, xboxCrouchToggleOk, xboxJumpAndL3JetsOk,
             xboxButtonsAndViewOk, xboxStickMoveLookDashOk);

    // --- 6-Story Central Tower, E-W Highway Branch, Circular Road, Balconies & Neon Variety ---
    bool centralTowerRampsOk = false;
    bool centralHighwayBranchOk = false;
    bool skyscrapersBalconiesNeonOk = false;
    {
        Game cg(MatchConfig::survival(10));
        cg.smokeMode = true;

        // 1. Verify expanded Central Complex (3 full 60x48 ground rooms, 2 full 60x48
        //    second-floor rooms, highway through center room, ramps & upper tower above
        //    north room) and walking up internal Ramp 0 (0 -> 13u) smoothly!
        PlayerRobot climber(cg.damageSystem, &cg.arena, &cg.debrisSystem);
        climber.setHighway(&cg.highway);
        climber.position = Vector3{22.0f, 0.0f, 62.4f};
        climber.yaw = -PI * 0.5f;  // climb -X along North Tower Lobby Ramp 0 (x: +20 -> -16)
        InputManager climbIn;
        climbIn.setMoveState(true, false, false, false);
        for (int f = 0; f < 320; ++f) {
            climber.update(kSmokeDelta, climbIn, -PI * 0.5f,
                           Vector3{climber.position.x - 10.0f, climber.position.y, 62.4f});
        }
        const bool expandedLayoutOk =
            std::fabs(cg.centralTower.spec().halfX - 30.0f) < 1e-3f &&
            std::fabs(cg.centralTower.spec().halfZ - 72.0f) < 1e-3f &&
            std::fabs(cg.centralTower.spec().roomDepth - 48.0f) < 1e-3f &&
            cg.cityLayout.circularRoad.radius >= 85.0f;
        centralTowerRampsOk =
            cg.centralTower.enabled() &&
            expandedLayoutOk &&
            cg.centralTower.spec().floors == 6 &&
            std::fabs(cg.centralTower.spec().floorHeight - WeaponsFactorySystem::kFloorHeight) < 1e-3f &&
            cg.centralTower.groundRoomCount() == 3 &&
            cg.centralTower.secondFloorRoomCount() == 2 &&
            climber.position.x < -14.0f &&
            std::fabs(climber.position.y - CentralTowerSystem::kFloorHeight) < 0.35f;

        // 2. Verify East-West highway cross-branch exists at z=0 intersecting the Central Tower!
        const float hwyCenterY = cg.highway.groundHeight(Vector3{0.0f, 10.0f, 0.0f}, 10.0f, 2.0f);
        const float hwyEastY = cg.highway.groundHeight(Vector3{-180.0f, 10.0f, 0.0f}, 10.0f, 2.0f);
        const float hwyWestY = cg.highway.groundHeight(Vector3{180.0f, 10.0f, 0.0f}, 10.0f, 2.0f);
        centralHighwayBranchOk =
            std::fabs(hwyCenterY - 9.6f) < 0.25f &&
            std::fabs(hwyEastY - 9.6f) < 0.25f &&
            std::fabs(hwyWestY - 9.6f) < 0.25f;

        // 3. Verify surrounding futuristic skyscrapers (<= 14 floors), balconies on 6+ floor
        //    buildings, and >= 5 distinct neon strip colors across the city!
        int centralFutSkyscrapers = 0;
        bool maxFloorsRespected = true;
        bool ringClearOfBuildings = true;
        int tallWithBalcony = 0;
        std::vector<uint32_t> distinctNeons;
        const float ringOuterClear =
            cg.cityLayout.circularRoad.radius + cg.cityLayout.circularRoad.halfWidth;
        for (size_t i = 0; i < cg.buildings.size(); ++i) {
            const Building& b = cg.buildings[i];
            if (b.plannedFloors > 14) maxFloorsRespected = false;
            const float r = std::hypot(b.origin.x, b.origin.z);
            if (r < ringOuterClear) ringClearOfBuildings = false;
            if (r >= 98.0f && r <= 255.0f && b.style == BuildingStyle::Futuristic &&
                b.plannedFloors >= 9 && b.plannedFloors <= 14) {
                ++centralFutSkyscrapers;
            }
            if (b.floors >= 6) {
                for (const auto& p : b.pieces) {
                    if (p && p->type == PieceType::FloorPanel &&
                        p->half.x <= 2.6f && p->half.z <= 2.0f && p->floorIndex >= 2) {
                        ++tallWithBalcony;
                        break;
                    }
                }
            }
            if (b.style == BuildingStyle::Futuristic || b.style == BuildingStyle::Hybrid) {
                const uint32_t rgb = (static_cast<uint32_t>(b.primaryAccentColor.r) << 16) |
                                     (static_cast<uint32_t>(b.primaryAccentColor.g) << 8) |
                                     static_cast<uint32_t>(b.primaryAccentColor.b);
                if (std::find(distinctNeons.begin(), distinctNeons.end(), rgb) == distinctNeons.end()) {
                    distinctNeons.push_back(rgb);
                }
            }
        }
        // Verify redesigned octagonal Central Tower:
        //   - Open empty window frames let horizontal rays pass straight through (y = 19.5u)
        //   - Floor 3 cantilevered 45-deg angled corner viewing platform is walkable (y = 39.0u)
        //   - East highway slices cleanly through the Weapons Factory Rocket Foundry gap
        //     with zero wall collision at (-360, 9.6, 0) + curved merge fillets!
        float winHitDist = 0.0f;
        const bool windowOpenClear = !cg.centralTower.rayHit(
            Ray{Vector3{0.0f, 19.5f, -34.0f}, Vector3{0.0f, 0.0f, 1.0f}}, 14.0f, winHitDist);
        const float diagBalcY = cg.centralTower.groundHeight(
            Vector3{28.0f, 40.0f, 70.0f}, 40.0f, 2.0f);
        const bool factoryHwyTunnelClear =
            !cg.weaponsFactory.isBlockedXZ(Vector3{-360.0f, 9.6f, 0.0f}, 1.0f, 9.6f, 7.0f) &&
            !cg.weaponsFactory.isBlockedXZ(Vector3{-314.0f, 9.6f, 0.0f}, 1.0f, 9.6f, 7.0f) &&
            !cg.weaponsFactory.isBlockedXZ(Vector3{-412.0f, 9.6f, 0.0f}, 1.0f, 9.6f, 7.0f) &&
            std::fabs(cg.highway.groundHeight(Vector3{-360.0f, 10.0f, 0.0f}, 10.0f, 2.0f) - 9.6f) < 0.25f;
        // Curved trumpet merge deck at East junction (-486, 9.6, +14) should be walkable!
        const float curvedFlareY =
            cg.highway.groundHeight(Vector3{-486.0f, 10.0f, 14.0f}, 10.0f, 2.0f);
        centralTowerRampsOk = centralTowerRampsOk && windowOpenClear &&
                              std::fabs(diagBalcY - 39.0f) < 0.35f;
        centralHighwayBranchOk = centralHighwayBranchOk && factoryHwyTunnelClear &&
                                 std::fabs(curvedFlareY - 9.6f) < 0.35f;

        // Verify Central Building pieces are fully destroyable like other buildings:
        //   - Registered in DamageSystem & Arena spatial ray grid
        //   - Destroying a ground wall clears rayHit & XZ blocking through the breach
        //   - Destroying a single floor tile drops groundHeight locally while adjacent tiles hold
        //   - Destroying a 45-deg corner balcony clears its walkable ledge
        bool centralWallDestroyOk = false;
        bool centralFloorTileDestroyOk = false;
        bool centralBalcDestroyOk = false;
        const size_t ctPieceCount = cg.centralTower.destructiblePieces().size();
        {
            // Find an interior Room Divider wall at z = -24, x in [-20, -10], y = 4u
            BuildingPiece* wallTarget = nullptr;
            for (const auto& up : cg.centralTower.destructiblePieces()) {
                if (up && up->type == PieceType::WallPanel && up->floorIndex == 0 &&
                    std::fabs(up->center.z - (-24.0f)) < 1.2f &&
                    up->center.x < -8.5f && up->health > 0.0f) {
                    wallTarget = up.get();
                    break;
                }
            }
            if (wallTarget != nullptr) {
                const Ray rWall{Vector3{wallTarget->center.x, 4.0f, wallTarget->center.z - 6.0f},
                                Vector3{0.0f, 0.0f, 1.0f}};
                float hitT = 0.0f;
                const bool rayBefore = cg.centralTower.rayHit(rWall, 12.0f, hitT);
                const bool inRayGrid = [&]() {
                    for (BuildingPiece* cand : cg.arena.rayCandidates(rWall.position, rWall.direction, 12.0f)) {
                        if (cand == wallTarget) return true;
                    }
                    return false;
                }();
                cg.damageSystem.applyDamage(*wallTarget, wallTarget->maxHealth + 50.0f,
                                            wallTarget->center);
                const bool rayAfter = cg.centralTower.rayHit(rWall, 12.0f, hitT);
                const bool unblocked = !cg.centralTower.isBlockedXZ(
                    Vector3{wallTarget->center.x, 0.0f, wallTarget->center.z}, 0.8f, 0.0f, 5.0f);
                centralWallDestroyOk =
                    rayBefore && inRayGrid && wallTarget->health <= 0.0f &&
                    !rayAfter && unblocked;
            }

            // Find a South Rooftop Terrace FloorPanel tile at y = 13.0u (z in [-72, -24])
            BuildingPiece* floorTarget = nullptr;
            BuildingPiece* floorNeighbor = nullptr;
            for (const auto& up : cg.centralTower.destructiblePieces()) {
                if (up && up->type == PieceType::FloorPanel &&
                    std::fabs((up->center.y + up->half.y) - 13.0f) < 0.25f &&
                    up->center.z < -26.0f && up->center.z > -70.0f &&
                    std::fabs(up->center.x) < 18.0f && up->health > 0.0f) {
                    if (floorTarget == nullptr) floorTarget = up.get();
                    else if (Vector3Distance(up->center, floorTarget->center) > 10.0f) {
                        floorNeighbor = up.get();
                        break;
                    }
                }
            }
            if (floorTarget != nullptr && floorNeighbor != nullptr) {
                const Vector3 tilePos{floorTarget->center.x, 13.0f, floorTarget->center.z};
                const Vector3 nbrPos{floorNeighbor->center.x, 13.0f, floorNeighbor->center.z};
                const float yBefore = cg.centralTower.groundHeight(tilePos, 13.2f, 2.0f);
                cg.damageSystem.applyDamage(*floorTarget, floorTarget->maxHealth + 50.0f,
                                            floorTarget->center);
                const float yAfter = cg.centralTower.groundHeight(tilePos, 13.2f, 2.0f);
                const float nbrAfter = cg.centralTower.groundHeight(nbrPos, 13.2f, 2.0f);
                centralFloorTileDestroyOk =
                    std::fabs(yBefore - 13.0f) < 0.25f &&
                    yAfter < 1.0f &&
                    std::fabs(nbrAfter - 13.0f) < 0.25f;
            }

            // Destroy the Floor 3 45-degree corner balcony near (28, 39, 70)
            BuildingPiece* balcTarget = nullptr;
            for (const auto& up : cg.centralTower.destructiblePieces()) {
                if (up && up->type == PieceType::FloorPanel &&
                    std::fabs(up->yaw) > 0.2f &&
                    Vector3Distance(up->center, Vector3{28.0f, 38.7f, 70.0f}) < 6.0f) {
                    balcTarget = up.get();
                    break;
                }
            }
            if (balcTarget != nullptr) {
                const Vector3 outerLedge{29.2f, 40.0f, 71.2f};
                const float balcBeforeY = cg.centralTower.groundHeight(outerLedge, 40.0f, 2.0f);
                cg.damageSystem.applyDamage(*balcTarget, balcTarget->maxHealth + 50.0f,
                                            balcTarget->center);
                const float balcAfterY = cg.centralTower.groundHeight(outerLedge, 40.0f, 2.0f);
                centralBalcDestroyOk =
                    std::fabs(balcBeforeY - 39.0f) < 0.35f && balcAfterY < 1.0f;
            }
        }
        const bool centralDestructOk =
            ctPieceCount >= 200 && centralWallDestroyOk &&
            centralFloorTileDestroyOk && centralBalcDestroyOk;
        centralTowerRampsOk = centralTowerRampsOk && centralDestructOk;
        TraceLog(LOG_INFO,
                 "central-tower-destruct-smoke: pieces=%zu wall=%d floorTile=%d balcony=%d",
                 ctPieceCount, centralWallDestroyOk, centralFloorTileDestroyOk,
                 centralBalcDestroyOk);

        // Verify raised highway pillars stay completely off ground roads AND
        // overhead highway signs shatter apart into debris when walked through!
        int hwyPillarCount = 0;
        int hwyPillarsOnRoad = 0;
        int hwySignCount = 0;
        BuildingPiece* sampleSign = nullptr;
        for (const auto& up : cg.highway.building.pieces) {
            if (!up || up->health <= 0.0f) continue;
            if (up->type == PieceType::Pillar) {
                ++hwyPillarCount;
                bool onRoad = false;
                if (cg.cityLayout.circularRoad.enabled) {
                    const float r = std::hypot(
                        up->center.x - cg.cityLayout.circularRoad.center.x,
                        up->center.z - cg.cityLayout.circularRoad.center.z);
                    if (r >= cg.cityLayout.circularRoad.radius - cg.cityLayout.circularRoad.halfWidth &&
                        r <= cg.cityLayout.circularRoad.radius + cg.cityLayout.circularRoad.halfWidth) {
                        onRoad = true;
                    }
                }
                for (const CityRoad& road : cg.cityLayout.roads) {
                    if (geom::pointNearObbXz(up->center, 0.5f, road.center, road.half, road.yaw)) {
                        onRoad = true;
                        break;
                    }
                }
                if (onRoad) ++hwyPillarsOnRoad;
            } else if (up->fragileWalkThrough) {
                ++hwySignCount;
                if (sampleSign == nullptr && up->half.y >= 0.9f && up->half.y <= 1.2f) {
                    sampleSign = up.get();
                }
            }
        }
        bool signBreaksOnWalk = false;
        if (sampleSign != nullptr) {
            // Walk a small robot on the highway deck right through the overhead sign!
            const float deckY = cg.highway.deckTop();
            const Vector3 signPos = sampleSign->center;
            const Vector3 fwdDir{std::sin(sampleSign->yaw), 0.0f, std::cos(sampleSign->yaw)};
            const float walkYaw = sampleSign->yaw;
            PlayerRobot signWalker{cg.damageSystem, &cg.arena, &cg.debrisSystem,
                                   RobotClass::Standard};
            signWalker.setHighway(&cg.highway);
            signWalker.position = Vector3{signPos.x - fwdDir.x * 5.0f, deckY,
                                          signPos.z - fwdDir.z * 5.0f};
            signWalker.yaw = walkYaw;
            signWalker.rig.position = signWalker.position;
            InputManager walkIn;
            walkIn.setMoveState(true, false, false, false);
            const int debrisBefore = cg.debrisSystem.chunkCount();
            for (int f = 0; f < 90; ++f) {
                signWalker.update(kSmokeDelta, walkIn, walkYaw,
                                  Vector3Add(signWalker.position, Vector3Scale(fwdDir, 20.0f)));
            }
            const int debrisAfter = cg.debrisSystem.chunkCount();
            const float passedDot =
                (signWalker.position.x - signPos.x) * fwdDir.x +
                (signWalker.position.z - signPos.z) * fwdDir.z;
            signBreaksOnWalk =
                sampleSign->health <= 0.0f &&
                debrisAfter > debrisBefore &&
                passedDot > 1.5f;
        }
        const bool hwyPillarsOffRoadsOk = (hwyPillarCount >= 30 && hwyPillarsOnRoad == 0);
        const bool hwySignsBreakOk = (hwySignCount >= 24 && signBreaksOnWalk);
        centralHighwayBranchOk = centralHighwayBranchOk && hwyPillarsOffRoadsOk && hwySignsBreakOk;
        TraceLog(LOG_INFO,
                 "highway-pillars-signs-smoke: pillars=%d onRoad=%d signs=%d walkBreak=%d",
                 hwyPillarCount, hwyPillarsOnRoad, hwySignCount, signBreaksOnWalk);

        // Verify New Game starting spawn inside Basement Small Robot Factory AND
        // Respawn button workflow (20% level-XP loss + inventory cleared + revived at factory).
        const Vector3 fSpawn = cg.cityLayout.basement.factorySpawnPos;
        const bool factoryStartOk =
            Vector3Distance(cg.player.position, fSpawn) < 0.5f &&
            cg.player.position.y < -20.0f;
        cg.experience.awardExp(150);  // 150 / 200 XP toward Level 2
        cg.inventory.addItem(ItemId::ScrapMetal, 2.5f);
        cg.inventory.addItem(ItemId::LaserPistol, 1.0f);
        cg.damageSystem.applyDamage(cg.player, 1000.0f, cg.player.position, RobotPart::Torso);
        const bool respawnOffered = cg.gameOver && cg.hud.isRespawnAvailable() && !cg.playerAlive();
        cg.respawnPlayer();
        const bool respawnPenaltiesOk =
            !cg.gameOver && cg.playerAlive() &&
            Vector3Distance(cg.player.position, fSpawn) < 0.5f &&
            cg.experience.currentExp() == 120 &&  // exact 20% loss from 150 -> 120!
            cg.inventory.totalWeightTons() < 1e-4f &&
            cg.damageSystem.getHealth(cg.player) >= cg.player.maxHealth - 0.1f &&
            cg.damageSystem.getShield(cg.player) >= cg.player.maxShield - 0.1f;

        skyscrapersBalconiesNeonOk =
            centralFutSkyscrapers >= 8 && maxFloorsRespected && ringClearOfBuildings &&
            tallWithBalcony >= 6 && distinctNeons.size() >= 6 &&
            cg.cityLayout.circularRoad.enabled &&
            factoryStartOk && respawnOffered && respawnPenaltiesOk;
        TraceLog(LOG_INFO,
                 "basement-factory-respawn-smoke: start=%d offered=%d respawnOk=%d "
                 "openWin=%d diagBalc=%d wfGap=%d curveFlare=%d ringClear=%d",
                 factoryStartOk, respawnOffered, respawnPenaltiesOk,
                 windowOpenClear, std::fabs(diagBalcY - 39.0f) < 0.35f,
                 factoryHwyTunnelClear, std::fabs(curvedFlareY - 9.6f) < 0.35f,
                 ringClearOfBuildings);

        // Visual captures of:
        //  1) Redesigned octagonal Central Tower (angled walls, open windows, viewing platforms)
        //     + South basement ramp + refined building light fixtures + MSAA 4x
        //  2) Basement North Side Room Small Robot Factory
        //  3) East Raised Highway slicing through the Weapons Factory Rocket Foundry gap + curved junction
        cg.lighting.registerPointLight(
            Vector3{85.0f, 110.0f, -95.0f}, Vector3{0.88f, 0.92f, 1.0f},
            14.0f, 460.0f, false, 0, true);
        cg.lighting.registerPointLight(
            Vector3{-75.0f, 95.0f, 35.0f}, Vector3{0.86f, 0.92f, 1.0f},
            12.0f, 400.0f, false, 0, true);
        cg.lighting.update(kSmokeDelta);
        cg.camera.position = Vector3{135.0f, 86.0f, -135.0f};
        cg.camera.target = Vector3{0.0f, 24.0f, 16.0f};
        cg.draw();
        cg.draw();
        TakeScreenshot("smoke-central-tower-highway.png");

        // Underground Basement North Side Room Small Robot Factory capture!
        cg.lighting.registerPointLight(
            Vector3{0.0f, -10.0f, fSpawn.z - 10.0f}, Vector3{0.84f, 0.94f, 1.0f},
            8.0f, 140.0f, false, 0, true);
        cg.lighting.update(kSmokeDelta);
        cg.camera.position = Vector3{12.0f, -15.0f, fSpawn.z - 22.0f};
        cg.camera.target = Vector3{0.0f, -18.0f, fSpawn.z + 8.0f};
        cg.draw();
        cg.draw();
        TakeScreenshot("smoke-basement-factory.png");

        // East Raised Highway slicing cleanly through Rocket Foundry gap + curved oval merge!
        cg.lighting.registerPointLight(
            Vector3{-360.0f, 85.0f, -75.0f}, Vector3{0.92f, 0.88f, 0.82f},
            6.5f, 320.0f, false, 0, true);
        cg.lighting.update(kSmokeDelta);
        cg.camera.position = Vector3{-272.0f, 44.0f, -58.0f};
        cg.camera.target = Vector3{-380.0f, 14.0f, 0.0f};
        BeginDrawing();
        cg.draw();
        EndDrawing();
        TakeScreenshot("smoke-factory-highway-gap.png");
    }
    passed = passed && centralTowerRampsOk && centralHighwayBranchOk &&
             skyscrapersBalconiesNeonOk;
    TraceLog(LOG_INFO,
             "central-tower-skyline-smoke: ramps=%d hwyBranch=%d skyBalcNeon=%d",
             centralTowerRampsOk, centralHighwayBranchOk, skyscrapersBalconiesNeonOk);

    // --- Walk-action vs actual walking speed synchronization -----------------
    // Verifies that every robot class (SR1, SR2, Medium, Large, Titan) locks
    // its walk-cycle cadence to actual ground distance & leg length, scales
    // properly under crouch / aim / 1-leg limp / Leg Circuits / partial stick,
    // and settles to idle when zero ground distance is covered.
    bool walkClassMatchOk = false;
    bool walkModifiersOk = false;
    bool walkStoppedSettlesOk = false;
    {
        auto measureClassRate = [](RobotClass cls, float& outPhaseRate,
                                   float& outGroundSpeed,
                                   float& outFootTravelError) {
            DamageSystem ds;
            AIRobot bot{ds, nullptr, cls};
            bot.position = Vector3{0.0f, 0.0f, 0.0f};
            bot.yaw = 0.0f;
            bot.rig.pelvisYaw = 0.0f;
            bot.setMarchWaypoints({Vector3{0.0f, 0.0f, 200.0f}},
                                  Vector3{0.0f, 0.0f, 200.0f});
            const std::vector<AiTargetSnapshot> none;
            // Warm up 10 frames so pelvis aligns completely to +Z.
            for (int i = 0; i < 10; ++i) bot.update(kSmokeDelta, none);
            const float startZ = bot.position.z;
            const float startPhase = bot.walkPhase();
            constexpr int kFrames = 60;
            for (int i = 0; i < kFrames; ++i) bot.update(kSmokeDelta, none);
            const float elapsed = kFrames * kSmokeDelta;
            const float dist = bot.position.z - startZ;
            const float dPhase = bot.walkPhase() - startPhase;
            outGroundSpeed = dist / elapsed;
            outPhaseRate = dPhase / elapsed;
            const float legLen = bot.build().thighLen + bot.build().shinLen;
            const float cycleDist =
                (4.0f * legLen * std::sin(RobotRig::kWalkHipAmplitude)) /
                RobotRig::kWalkCadenceScale;
            const float footDist = (dPhase / (2.0f * PI)) * cycleDist;
            outFootTravelError = std::fabs(footDist - dist) / std::max(0.01f, dist);
        };

        float rSr1 = 0, sSr1 = 0, eSr1 = 1;
        float rSr2 = 0, sSr2 = 0, eSr2 = 1;
        float rMed = 0, sMed = 0, eMed = 1;
        float rLrg = 0, sLrg = 0, eLrg = 1;
        float rTit = 0, sTit = 0, eTit = 1;
        measureClassRate(RobotClass::ScoutSR1, rSr1, sSr1, eSr1);
        measureClassRate(RobotClass::Standard, rSr2, sSr2, eSr2);
        measureClassRate(RobotClass::Heavy, rMed, sMed, eMed);
        measureClassRate(RobotClass::Large, rLrg, sLrg, eLrg);
        measureClassRate(RobotClass::Titan, rTit, sTit, eTit);

        walkClassMatchOk =
            eSr1 < 0.02f && eSr2 < 0.02f && eMed < 0.02f &&
            eLrg < 0.02f && eTit < 0.02f &&
            rSr1 > rSr2 && rSr2 > rMed && rMed > rLrg && rLrg > rTit &&
            rSr2 < 7.5f && rTit < 1.4f && rLrg < 2.5f;

        // Player modifiers: partial analog stick (35%) slows cadence & shortens
        // stride; Leg Circuits (+50% speed) speeds cadence; 1-leg limp slows it.
        DamageSystem pDs;
        PlayerRobot p{pDs, nullptr, nullptr, RobotClass::Standard};
        p.position = Vector3{0.0f, 0.0f, 0.0f};
        p.yaw = 0.0f;
        p.rig.pelvisYaw = 0.0f;
        InputManager pIn;
        const Vector3 pAim{0.0f, 2.0f, 50.0f};

        // Full walk baseline.
        pIn.setMoveState(true, false, false, false);
        for (int i = 0; i < 10; ++i) p.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float ph0 = p.walkPhase();
        for (int i = 0; i < 40; ++i) p.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float rateFull = (p.walkPhase() - ph0) / (40 * kSmokeDelta);

        // Partial analog stick creep (~35% throttle via Xbox Left Stick).
        pIn.setMoveState(false, false, false, false);
        InputManager::GamepadSnapshot creepSnap{};
        creepSnap.connected = true;
        creepSnap.leftY = -0.46f;
        pIn.applyGamepadSnapshot(creepSnap, kSmokeDelta);
        for (int i = 0; i < 5; ++i) p.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float phCreep0 = p.walkPhase();
        for (int i = 0; i < 40; ++i) p.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float rateCreep = (p.walkPhase() - phCreep0) / (40 * kSmokeDelta);

        // One-leg limp (50% speed).
        pIn.applyGamepadSnapshot(InputManager::GamepadSnapshot{}, kSmokeDelta);
        pIn.setMoveState(true, false, false, false);
        p.parts[static_cast<int>(RobotPart::LegL)].health = 0.0f;
        p.parts[static_cast<int>(RobotPart::LegL)].destroyed = true;
        p.rig.legDestroyed[0] = true;
        const float phLimp0 = p.walkPhase();
        for (int i = 0; i < 40; ++i) p.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float rateLimp = (p.walkPhase() - phLimp0) / (40 * kSmokeDelta);

        // Zero-leg immobilized: holding W must NOT run in place!
        p.parts[static_cast<int>(RobotPart::LegR)].health = 0.0f;
        p.parts[static_cast<int>(RobotPart::LegR)].destroyed = true;
        p.rig.legDestroyed[1] = true;
        const float phStop0 = p.walkPhase();
        for (int i = 0; i < 40; ++i) p.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float dPhaseStopped = std::fabs(p.walkPhase() - phStop0);
        walkStoppedSettlesOk =
            dPhaseStopped < 1e-4f &&
            std::fabs(p.rig.legLeftX) + std::fabs(p.rig.legRightX) < 0.02f;

        // Leg Circuits boost (+50% speed on fresh player): faster cadence than baseline.
        PlayerRobot fastP{pDs, nullptr, nullptr, RobotClass::Standard};
        fastP.position = Vector3{0.0f, 0.0f, 0.0f};
        fastP.yaw = 0.0f;
        fastP.rig.pelvisYaw = 0.0f;
        SkillSystem fastSkills;
        fastSkills.addSkillPoints(5);
        for (int i = 0; i < 5; ++i) fastSkills.investPoint(SkillId::LegCircuits);
        fastP.applySkills(fastSkills);
        pIn.setMoveState(true, false, false, false);
        for (int i = 0; i < 10; ++i) fastP.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float phFast0 = fastP.walkPhase();
        for (int i = 0; i < 40; ++i) fastP.update(kSmokeDelta, pIn, 0.0f, pAim);
        const float rateFast = (fastP.walkPhase() - phFast0) / (40 * kSmokeDelta);

        walkModifiersOk =
            rateCreep > 1.0f && rateCreep < rateFull * 0.72f &&
            rateLimp > 1.8f && rateLimp < rateFull * 0.85f &&
            rateFast > rateFull * 1.15f;
    }
    passed = passed && walkClassMatchOk && walkModifiersOk && walkStoppedSettlesOk;
    TraceLog(LOG_INFO,
             "walk-speed-sync-smoke: classes=%d modifiers=%d stopped=%d",
             walkClassMatchOk, walkModifiersOk, walkStoppedSettlesOk);

    // --- Travel speed -> KM/H calculation & HUD speedometer display ----------
    bool speedKmhMathOk = false;
    bool speedKmhHudOk = false;
    {
        DamageSystem sDs;
        PlayerRobot sp{sDs, nullptr, nullptr, RobotClass::Standard};
        sp.position = Vector3{0.0f, 0.0f, 0.0f};
        sp.yaw = 0.0f;
        InputManager sIn;
        const Vector3 sAim{0.0f, 2.0f, 50.0f};

        // 1. Standing still -> 0.0 km/h.
        sIn.setMoveState(false, false, false, false);
        sp.update(kSmokeDelta, sIn, 0.0f, sAim);
        const bool idleZero = sp.currentSpeedKmh() < 0.05f;

        // 2. Normal SR2 walk (12 u/s -> 43.2 km/h).
        sIn.setMoveState(true, false, false, false);
        for (int i = 0; i < 30; ++i) sp.update(kSmokeDelta, sIn, 0.0f, sAim);
        const float walkKmh = sp.currentSpeedKmh();
        const bool walkOk = std::fabs(walkKmh - (kRobotBaseSpeed * kUnitsPerSecToKmh)) < 0.25f;

        // 3. Crouch walk (3 u/s -> 10.8 km/h).
        sIn.setCrouchState(true);
        for (int i = 0; i < 30; ++i) sp.update(kSmokeDelta, sIn, 0.0f, sAim);
        const float crouchKmh = sp.currentSpeedKmh();
        const bool crouchOk =
            std::fabs(crouchKmh - (kRobotBaseSpeed * robotMove::kCrouchSpeedScale * kUnitsPerSecToKmh)) < 0.25f;
        sIn.setCrouchState(false);

        // 4. Dash (30 u/s -> 108.0 km/h while held).
        sIn.setDashState(true, true);
        sp.update(kSmokeDelta, sIn, 0.0f, sAim);
        sIn.setDashState(false, true);
        for (int i = 0; i < 10; ++i) sp.update(kSmokeDelta, sIn, 0.0f, sAim);
        sIn.setDashState(false, false);
        const float dashKmh = sp.currentSpeedKmh();
        const bool dashOk =
            std::fabs(dashKmh - (kRobotBaseSpeed * robotMove::kDashSpeedScale * kUnitsPerSecToKmh)) < 0.5f;

        speedKmhMathOk = idleZero && walkOk && crouchOk && dashOk;

        // 5. Live Game HUD displays converted KM/H cleanly while walking.
        Game hudSpdGame(MatchConfig::duel());
        hudSpdGame.smokeMode = true;
        hudSpdGame.input.setMoveState(true, false, false, false);
        for (int f = 0; f < 45; ++f) {
            hudSpdGame.frame(kSmokeDelta);
        }
        speedKmhHudOk = std::fabs(hudSpdGame.hud.speedKmh() - 43.2f) < 2.0f;
        hudSpdGame.draw();
        hudSpdGame.draw();
        TakeScreenshot("smoke-speed-hud.png");
    }
    passed = passed && speedKmhMathOk && speedKmhHudOk;
    TraceLog(LOG_INFO, "speed-kmh-hud-smoke: math=%d hud=%d",
             speedKmhMathOk, speedKmhHudOk);

    // --- Independent arm aiming & realistic shoulder ROM smoke test ----------
    // Verifies that robot arms aim independently of torso yaw onto exact 3D
    // targets (off-axis dual pistols/rifles, close-range convergence, two-handed
    // rifles/pistols, realistic shoulder ROM clamps, and player/AI torso lead).
    bool armOffAxisOk = false;
    bool armConvergeOk = false;
    bool armTwoHandOk = false;
    bool armRomClampOk = false;
    bool armTorsoLeadOk = false;
    {
        // 1. Dual-weapon off-axis tracking (SR2 torso facing +Z, target 45 deg right & up):
        RobotRig sr2{standardBuild()};
        sr2.position = Vector3{0.0f, 0.0f, 0.0f};
        sr2.yaw = 0.0f;
        sr2.pelvisYaw = 0.0f;
        const Vector3 rightTarget{-20.0f, 10.0f, 20.0f};
        sr2.aimArmsAt(rightTarget, 1.0f);
        const Vector3 rightArmFwd = sr2.armForwardWorld(true);  // -X side arm (free outward swing)
        const Vector3 toTargetR = Vector3Normalize(
            Vector3Subtract(rightTarget, sr2.muzzleWorld(true)));
        const float rightDot = Vector3DotProduct(rightArmFwd, toTargetR);
        // Right-side (-X) arm points dead-on at target (~-45 deg), while opposite (+X)
        // arm clamps cleanly at inward ROM (-kArmMaxInwardYaw = -0.49 rad) without chest clip!
        armOffAxisOk =
            rightDot > 0.992f &&
            sr2.armAimYaw(true) < -0.60f && sr2.armAimYaw(true) > -RobotRig::kArmMaxOutwardYaw &&
            std::fabs(sr2.armAimYaw(false) - (-RobotRig::kArmMaxInwardYaw)) < 0.02f;

        // 2. Close-range convergence: aiming straight ahead at (0, 5, 10), BOTH arms
        //    converge inward onto the exact 3D point instead of splaying outward!
        const Vector3 closeTarget{0.0f, 5.0f, 10.0f};
        sr2.aimArmsAt(closeTarget, 0.0f);  // even while hip-firing!
        const Vector3 fwdL = sr2.armForwardWorld(true);
        const Vector3 fwdR = sr2.armForwardWorld(false);
        const float dotL = Vector3DotProduct(
            fwdL, Vector3Normalize(Vector3Subtract(closeTarget, sr2.muzzleWorld(true))));
        const float dotR = Vector3DotProduct(
            fwdR, Vector3Normalize(Vector3Subtract(closeTarget, sr2.muzzleWorld(false))));
        armConvergeOk =
            sr2.armAimYaw(true) > 0.04f && sr2.armAimYaw(false) < -0.04f &&
            dotL > 0.985f && dotR > 0.985f;

        // 3. Two-handed rifle (Medium) & two-handed pistol (SR1) track off-axis 3D targets!
        RobotRig med{heavyBuild()};
        med.position = Vector3{0.0f, 0.0f, 0.0f};
        med.yaw = 0.0f;
        const Vector3 leftUpTarget{14.0f, 15.0f, 24.0f};
        med.aimArmsAt(leftUpTarget, 1.0f);
        const Vector3 rifleFwd = med.armForwardWorld(false);
        const Vector3 toLeftUp = Vector3Normalize(
            Vector3Subtract(leftUpTarget, med.muzzleWorld(false)));
        RobotRig sr1{scoutSR1Build()};
        sr1.position = Vector3{0.0f, 0.0f, 0.0f};
        sr1.yaw = 0.0f;
        sr1.aimArmsAt(leftUpTarget, 1.0f);
        const Vector3 sr1Fwd = sr1.armForwardWorld(true);
        const Vector3 toLeftUpSr1 = Vector3Normalize(
            Vector3Subtract(leftUpTarget, sr1.muzzleWorld(true)));
        armTwoHandOk =
            Vector3DotProduct(rifleFwd, toLeftUp) > 0.992f &&
            Vector3DotProduct(sr1Fwd, toLeftUpSr1) > 0.992f;

        // 4. Behind-the-back realistic ROM clamp: target 135 deg behind +X clamps cleanly!
        sr2.aimArmsAt(Vector3{20.0f, 4.0f, -20.0f}, 1.0f);
        armRomClampOk =
            std::fabs(sr2.armAimYaw(false) - RobotRig::kArmMaxOutwardYaw) < 0.02f &&
            std::fabs(sr2.armAimYaw(true) - RobotRig::kArmMaxInwardYaw) < 0.02f;

        // 5. Player 3P rapid turn: arms snap straight onto the 40-deg side target on
        //    frame 1 while the torso turns smoothly behind them!
        DamageSystem leadDs;
        PlayerRobot leadP{leadDs, nullptr, nullptr, RobotClass::Standard};
        leadP.position = Vector3{0.0f, 0.0f, 0.0f};
        leadP.yaw = 0.0f;
        leadP.rig.yaw = 0.0f;
        leadP.rig.hideFace = false;
        InputManager leadIn;
        const float targetYaw = -0.70f;  // ~40 deg to the right (-X)
        const Vector3 leadAim{std::sin(targetYaw) * 30.0f, 5.0f, std::cos(targetYaw) * 30.0f};
        leadP.update(kSmokeDelta, leadIn, targetYaw, leadAim);
        const Vector3 pArmFwd = leadP.rig.armForwardWorld(true);
        const Vector3 pToAim = Vector3Normalize(
            Vector3Subtract(leadAim, leadP.rig.muzzleWorld(true)));
        armTorsoLeadOk =
            std::fabs(leadP.yaw - targetYaw) > 0.15f &&  // torso smoothly trailing
            Vector3DotProduct(pArmFwd, pToAim) > 0.990f; // arm already locked on target!
    }
    passed = passed && armOffAxisOk && armConvergeOk && armTwoHandOk &&
             armRomClampOk && armTorsoLeadOk;
    TraceLog(LOG_INFO,
             "independent-arm-aim-smoke: offAxis=%d converge=%d twoHand=%d romClamp=%d torsoLead=%d",
             armOffAxisOk, armConvergeOk, armTwoHandOk, armRomClampOk, armTorsoLeadOk);

    // --- New Game Intro Cutscene, Industrial Surfaces & Body Shield smoke ---
    bool introArtOk = false;
    bool introTimingOk = false;
    bool industrialTexOk = false;
    bool bodyShieldOk = false;
    {
        IntroCutscene cut;
        cut.start(StarterMech::SR1);
        const bool sr1Loaded = cut.hasArtworkTexture();
        cut.start(StarterMech::SR2);
        const bool sr2Loaded = cut.hasArtworkTexture();
        introArtOk = sr1Loaded && sr2Loaded;

        // Render Scene phase with dialogue box fully revealed ("It is finally time.......").
        for (int i = 0; i < 150; ++i) cut.update(kSmokeDelta);  // 2.5s
        BeginDrawing();
        cut.draw();
        EndDrawing();
        TakeScreenshot("smoke-intro-scene.png");

        // Advance to Upload phase and verify hours -> days -> 10.2 years over 6.0s real-time.
        cut.advanceToUpload();
        const bool startZero = (cut.uploadProgress() < 0.001f);
        for (int i = 0; i < 36; ++i) cut.update(kSmokeDelta);  // 0.6s
        const std::string tHours = cut.formattedTimeTaken();
        const bool inHours = (tHours.find("hours") != std::string::npos);

        for (int i = 0; i < 144; ++i) cut.update(kSmokeDelta);  // 3.0s total (50%)
        const std::string tDays = cut.formattedTimeTaken();
        const bool inDays = (tDays.find("days") != std::string::npos);
        const float midPct = cut.uploadProgress();
        BeginDrawing();
        cut.draw();
        EndDrawing();
        TakeScreenshot("smoke-intro-terminal.png");

        for (int i = 0; i < 180; ++i) cut.update(kSmokeDelta);  // 6.0s total (100%)
        const std::string tFinal = cut.formattedTimeTaken();
        const float endPct = cut.uploadProgress();
        const bool finalYears = (tFinal == "10.2 years") && (endPct >= 0.999f);

        IntroCutsceneAction finAct = IntroCutsceneAction::None;
        for (int i = 0; i < 40 && finAct != IntroCutsceneAction::Finished; ++i) {
            finAct = cut.update(kSmokeDelta);
        }
        introTimingOk = startZero && inHours && inDays &&
                        midPct > 0.48f && midPct < 0.52f &&
                        finalYears && finAct == IntroCutsceneAction::Finished;

        // Verify cutscene acts as a loading screen: holds at 99% while matchReady=false,
        // completes once matchReady=true, and Game::stepDeferredLoad() builds a full
        // Survival match incrementally across cutscene frames.
        bool loadHoldOk = false;
        bool deferredLoadOk = false;
        bool mechGuardOk = false;
        {
            cut.start(StarterMech::SR1);
            cut.advanceToUpload();
            for (int i = 0; i < 400; ++i) {
                (void)cut.update(kSmokeDelta, /*matchReady=*/false);
            }
            const bool heldAt99 = cut.isWaitingForLoad() &&
                                  cut.uploadProgress() <= 0.991f &&
                                  cut.phase() == IntroCutscene::Phase::Uploading;
            IntroCutsceneAction afterReady = IntroCutsceneAction::None;
            for (int i = 0; i < 40 && afterReady != IntroCutsceneAction::Finished; ++i) {
                afterReady = cut.update(kSmokeDelta, /*matchReady=*/true);
            }
            loadHoldOk = heldAt99 && !cut.isWaitingForLoad() &&
                         afterReady == IntroCutsceneAction::Finished;

            const MatchConfig defCfg = MatchConfig::survival(kMaxSurvivalAiRobots, StarterMech::SR1);
            CityLayout preLayout = Game::makeLayoutForConfig(defCfg);
            Game defGame(defCfg, std::move(preLayout), /*deferredLoad=*/true);
            const bool startsIncomplete = !defGame.isLoadComplete();
            int steps = 0;
            while (!defGame.isLoadComplete() && steps < 400) {
                (void)defGame.stepDeferredLoad(0.005);
                ++steps;
            }
            deferredLoadOk = startsIncomplete && defGame.isLoadComplete() &&
                             steps >= 2 &&
                             defGame.buildings.size() >= 400 &&
                             defGame.aiRobots.size() == static_cast<size_t>(kMaxSurvivalAiRobots);

            MechSelectMenu msm;
            msm.open(StarterMech::SR2);
            mechGuardOk = (msm.update() == MechSelectAction::None);
        }
        introTimingOk = introTimingOk && loadHoldOk && deferredLoadOk && mechGuardOk;
        TraceLog(LOG_INFO,
                 "cutscene-loading-smoke: loadHold=%d deferredLoad=%d mechGuard=%d",
                 loadHoldOk, deferredLoadOk, mechGuardOk);
        cut.unload();

        // Verify IndustrialFloor / IndustrialWall PBR pairs + body-conforming shield render.
        Game shGame(MatchConfig::duel());
        shGame.smokeMode = true;
        industrialTexOk =
            shGame.lighting.surfaceTexturesReady() &&
            std::fabs(LightingSystem::tileSizeFor(SurfaceKind::IndustrialFloor) - 8.0f) < 1e-3f &&
            std::fabs(LightingSystem::tileSizeFor(SurfaceKind::IndustrialWall) - 6.0f) < 1e-3f;
        if (!shGame.aiRobots.empty()) {
            AIRobot& bot = *shGame.aiRobots.front();
            bot.position = Vector3{0.0f, 0.0f, 12.0f};
            bot.yaw = PI;
            bot.rig.position = bot.position;
            bot.rig.yaw = PI;
            bot.rig.pelvisYaw = PI;
            bot.rig.shieldFlashTimer = RobotRig::kShieldFlashDuration;
            shGame.camera.position = Vector3{0.0f, 4.2f, 2.5f};
            shGame.camera.target = Vector3{0.0f, 3.6f, 12.0f};
            shGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            shGame.camera.fovy = 56.0f;
            shGame.lighting.update(kSmokeDelta);
            shGame.draw();
            shGame.draw();
            TakeScreenshot("smoke-body-shield.png");
            bodyShieldOk = (bot.rig.shieldFlashTimer > 0.0f);
        }
    }
    passed = passed && introArtOk && introTimingOk && industrialTexOk && bodyShieldOk;
    TraceLog(LOG_INFO,
             "intro-shield-factory-smoke: introArt=%d introTiming=%d industrialTex=%d bodyShield=%d",
             introArtOk, introTimingOk, industrialTexOk, bodyShieldOk);

    // --- Delayed Metal Pillar Collapse (0.5s after building/floor collapse) ---
    bool pillarUpperDelayOk = false;
    bool pillarUpperSettleOk = false;
    bool pillarGroundSettleOk = false;
    {
        // Case A: Partial upper-floor collapse (floor 2 of a 5-story building)
        DamageSystem pDs;
        DebrisSystem pDebris(pDs);
        std::vector<Building> pBuildings;
        BuildingSpec pSpec;
        pSpec.position = Vector3{0.0f, 0.0f, 0.0f};
        pSpec.floorsOverride = 5;
        pSpec.seed = 19;
        pBuildings.push_back(createBuilding(pSpec, pDs));
        CollapseSystem pCollapse(&pBuildings, pDs);
        Building& b = pBuildings.front();

        std::vector<BuildingPiece*> floor2Walls;
        BuildingPiece* samplePillar = nullptr;
        for (const auto& p : b.pieces) {
            if (!p) continue;
            if (p->type == PieceType::Pillar && samplePillar == nullptr) {
                samplePillar = p.get();
            }
            if (p->floorIndex == 2 &&
                (p->type == PieceType::WallPanel || p->type == PieceType::WindowFrame ||
                 p->type == PieceType::WindowGlass)) {
                floor2Walls.push_back(p.get());
            }
        }
        const float origTopY = samplePillar ? (samplePillar->center.y + samplePillar->half.y) : 0.0f;
        const float foundH = samplePillar ? (samplePillar->center.y - samplePillar->half.y) : 0.6f;
        const float expectedFloor2TopY = foundH + 2.0f * b.floorHeight;

        for (size_t i = 0; i < floor2Walls.size() &&
                           b.structuralRatio(2) <= CollapseSystem::kCollapseRatio; ++i) {
            pDs.applyDamage(*floor2Walls[i], 1.0e6f, floor2Walls[i]->center, RobotPart::None);
        }

        const std::vector<CollapseSystem::RobotTarget> noBots;
        // Advance 0.40s (< 0.5s delay): pillar must NOT have started collapsing yet!
        for (int i = 0; i < 24; ++i) pCollapse.update(kSmokeDelta, noBots);
        const float topAt040 = samplePillar ? (samplePillar->center.y + samplePillar->half.y) : 0.0f;
        // Advance another 0.25s (total 0.65s > 0.5s): pillar must now be actively collapsing!
        for (int i = 0; i < 15; ++i) pCollapse.update(kSmokeDelta, noBots);
        const float topAt065 = samplePillar ? (samplePillar->center.y + samplePillar->half.y) : 0.0f;
        pillarUpperDelayOk =
            samplePillar != nullptr &&
            std::fabs(topAt040 - origTopY) < 0.05f &&
            topAt065 < origTopY - 0.10f;

        // Finish settling (3.0s): pillar top must rest flush at Floor 2 height (standing stub)!
        for (int i = 0; i < 180; ++i) pCollapse.update(kSmokeDelta, noBots);
        const float settledTop2 = samplePillar ? (samplePillar->center.y + samplePillar->half.y) : 0.0f;
        pillarUpperSettleOk =
            samplePillar != nullptr &&
            !samplePillar->pillarCollapsePending &&
            samplePillar->state == PieceState::Standing &&
            std::fabs(settledTop2 - expectedFloor2TopY) < 0.15f;

        // Case B: Ground-floor collapse (floor 0) drops surviving pillars all the way to foundation!
        std::vector<BuildingPiece*> floor0Walls;
        for (const auto& p : b.pieces) {
            if (p && p->health > 0.0f && p->floorIndex == 0 &&
                (p->type == PieceType::WallPanel || p->type == PieceType::WindowFrame ||
                 p->type == PieceType::WindowGlass)) {
                floor0Walls.push_back(p.get());
            }
        }
        for (size_t i = 0; i < floor0Walls.size() &&
                           b.structuralRatio(0) <= CollapseSystem::kCollapseRatio; ++i) {
            pDs.applyDamage(*floor0Walls[i], 1.0e6f, floor0Walls[i]->center, RobotPart::None);
        }
        for (int i = 0; i < 24; ++i) pCollapse.update(kSmokeDelta, noBots);  // 0.40s -> still at floor 2
        const float top0BeforeDelay = samplePillar ? (samplePillar->center.y + samplePillar->half.y) : 0.0f;
        for (int i = 0; i < 180; ++i) pCollapse.update(kSmokeDelta, noBots);  // settle -> ground!
        const float settledTop0 = samplePillar ? (samplePillar->center.y + samplePillar->half.y) : 0.0f;
        pillarGroundSettleOk =
            samplePillar != nullptr &&
            std::fabs(top0BeforeDelay - expectedFloor2TopY) < 0.15f &&
            !samplePillar->pillarCollapsePending &&
            samplePillar->state == PieceState::Fallen &&
            settledTop0 <= foundH + 0.45f;
    }
    passed = passed && pillarUpperDelayOk && pillarUpperSettleOk && pillarGroundSettleOk;
    TraceLog(LOG_INFO,
             "pillar-delayed-collapse-smoke: delay05=%d upperFloor=%d groundFloor=%d",
             pillarUpperDelayOk, pillarUpperSettleOk, pillarGroundSettleOk);

    // --- Titan Artillery Self-Blast Avoidance & Instant Building Collapse ---
    bool titanArtillerySafeReposOk = false;
    bool titanArtilleryCloseReposOk = false;
    bool titanWalkCollapseInstantOk = false;
    {
        // 1a. Overhead obstruction self-blast avoidance & safe repositioning:
        //     Place a Titan underneath a high overhead canopy slab (y = 26..29u,
        //     above the Titan's 22.2u body so walking under it cannot crush it).
        //     Launching an artillery shell from underneath clips the canopy right
        //     above the Titan inside the 12u splash radius! Confirm the Titan
        //     holds fire, walks out from underneath to a clear firing spot, and
        //     then launches safely with ZERO self-damage!
        DamageSystem aDs;
        Arena aArena(400.0f);
        std::vector<Building> aBlds;
        {
            Building canopyBld;
            auto canopy = std::make_unique<BuildingPiece>();
            canopy->type = PieceType::WallPanel;
            canopy->floorIndex = 3;
            canopy->center = Vector3{0.0f, 27.5f, 4.0f};
            canopy->half = Vector3{14.0f, 1.5f, 14.0f};
            canopy->health = canopy->maxHealth = 1.0e6f;
            canopy->baseColor = ColorHex(0x888888);
            aDs.registerEntity(*canopy);
            canopyBld.pieces.push_back(std::move(canopy));
            aBlds.push_back(std::move(canopyBld));
            aArena.addBuildingPieces(aBlds.back().pieces, aDs);
        }
        TacticalMap aMap;
        aMap.configure(&aArena, &aBlds, nullptr);
        RocketSystem aRockets(aDs, &aArena, nullptr, nullptr);

        AIRobot aTitan(aDs, nullptr, RobotClass::Titan);
        aTitan.teamId = kEnemyTeam;
        aTitan.setWorld(&aArena, &aMap);
        aTitan.position = Vector3{0.0f, 0.0f, 0.0f};
        aTitan.yaw = 0.0f;
        aTitan.rig.position = aTitan.position;
        aTitan.rig.yaw = 0.0f;

        PlayerRobot aPlayer(aDs, &aArena, nullptr);
        aPlayer.teamId = kPlayerTeam;
        aPlayer.position = Vector3{0.0f, 0.0f, 120.0f};
        aPlayer.rig.position = aPlayer.position;

        const bool unsafeAtStart =
            !aTitan.isArtilleryShotSafeFrom(aTitan.position, aPlayer.position, 0.0f);

        bool firedDuringRepos = false;
        bool firedSafely = false;
        bool sawRepos = false;
        aTitan.onFireArtillery([&](const Vector3& o, const Vector3& v) {
            if (!aTitan.isArtilleryShotSafeFrom(aTitan.position, aPlayer.position, aTitan.yaw)) {
                firedDuringRepos = true;
            } else {
                firedSafely = true;
            }
            aRockets.fireArtilleryShell(o, v, &aTitan);
        });

        const float titanHpStart = aTitan.totalPartsHealth() + aDs.getShield(aTitan);
        AiTargetSnapshot pSnap{};
        pSnap.entity = &aPlayer;
        pSnap.position = aPlayer.position;
        pSnap.yaw = PI;
        pSnap.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
        pSnap.health = aPlayer.health;
        pSnap.maxHealth = aPlayer.maxHealth;
        pSnap.teamId = kPlayerTeam;
        pSnap.isPlayer = true;
        for (int f = 0; f < 480 && !firedSafely; ++f) {
            aTitan.update(kSmokeDelta, {pSnap});
            if (aTitan.isRepositioningForArtillery()) sawRepos = true;
            aRockets.update(kSmokeDelta);
        }
        for (int f = 0; f < 240; ++f) aRockets.update(kSmokeDelta);
        const float titanHpEnd = aTitan.totalPartsHealth() + aDs.getShield(aTitan);
        const bool noSelfDmg = std::fabs(titanHpEnd - titanHpStart) < 1e-3f;
        const bool movedToNewSpot = Vector3Distance(aTitan.position, Vector3{0.0f, 0.0f, 0.0f}) > 6.0f;
        titanArtillerySafeReposOk =
            unsafeAtStart && sawRepos && !firedDuringRepos &&
            movedToNewSpot && firedSafely && noSelfDmg;
        if (!titanArtillerySafeReposOk) {
            TraceLog(LOG_INFO,
                     "titan-artillery-canopy-diag: unsafe=%d sawRepos=%d firedUnsafe=%d moved=%d firedSafe=%d noSelfDmg=%d pos=(%.1f,%.1f)",
                     unsafeAtStart, sawRepos, firedDuringRepos, movedToNewSpot,
                     firedSafely, noSelfDmg, aTitan.position.x, aTitan.position.z);
        }

        // 1b. Close-range target self-blast avoidance: player stands only 9u
        //     away (well inside the Titan's artillery blast danger zone).
        //     Confirm Titan holds artillery fire, backs out to a safe firing
        //     position beyond the splash radius, and fires with ZERO self-damage!
        DamageSystem bDs;
        Arena bArena(400.0f);
        TacticalMap bMap;
        bMap.configure(&bArena, nullptr, nullptr);
        RocketSystem bRockets(bDs, &bArena, nullptr, nullptr);
        AIRobot bTitan(bDs, nullptr, RobotClass::Titan);
        bTitan.teamId = kEnemyTeam;
        bTitan.setWorld(&bArena, &bMap);
        bTitan.position = Vector3{0.0f, 0.0f, 0.0f};
        bTitan.yaw = 0.0f;

        PlayerRobot bPlayer(bDs, &bArena, nullptr);
        bPlayer.teamId = kPlayerTeam;
        bPlayer.position = Vector3{0.0f, 0.0f, 9.0f};
        const bool closeUnsafe =
            !bTitan.isArtilleryShotSafeFrom(bTitan.position, bPlayer.position, 0.0f);
        bool closeSawRepos = false;
        bool closeFiredSafe = false;
        bool closeFiredUnsafe = false;
        bTitan.onFireArtillery([&](const Vector3& o, const Vector3& v) {
            if (!bTitan.isArtilleryShotSafeFrom(bTitan.position, bPlayer.position, bTitan.yaw)) {
                closeFiredUnsafe = true;
            } else {
                closeFiredSafe = true;
            }
            bRockets.fireArtilleryShell(o, v, &bTitan);
        });
        const float bHpStart = bTitan.totalPartsHealth() + bDs.getShield(bTitan);
        AiTargetSnapshot bSnap{};
        bSnap.entity = &bPlayer;
        bSnap.position = bPlayer.position;
        bSnap.yaw = PI;
        bSnap.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
        bSnap.health = bPlayer.health;
        bSnap.maxHealth = bPlayer.maxHealth;
        bSnap.teamId = kPlayerTeam;
        bSnap.isPlayer = true;
        for (int f = 0; f < 480 && !closeFiredSafe; ++f) {
            bTitan.update(kSmokeDelta, {bSnap});
            if (bTitan.isRepositioningForArtillery()) closeSawRepos = true;
            bRockets.update(kSmokeDelta);
        }
        for (int f = 0; f < 240; ++f) bRockets.update(kSmokeDelta);
        const float bHpEnd = bTitan.totalPartsHealth() + bDs.getShield(bTitan);
        const bool bNoSelfDmg = std::fabs(bHpEnd - bHpStart) < 1e-3f;
        titanArtilleryCloseReposOk =
            closeUnsafe && closeSawRepos && !closeFiredUnsafe &&
            closeFiredSafe && bNoSelfDmg;
        if (!titanArtilleryCloseReposOk) {
            TraceLog(LOG_INFO,
                     "titan-artillery-close-diag: unsafe=%d sawRepos=%d firedUnsafe=%d firedSafe=%d noSelfDmg=%d dist=%.1f",
                     closeUnsafe, closeSawRepos, closeFiredUnsafe, closeFiredSafe,
                     bNoSelfDmg, Vector3Distance(bTitan.position, bPlayer.position));
        }

        // 2. Titan walking into a building collapses the ENTIRE building straight away!
        DamageSystem cDs;
        Arena cArena(300.0f);
        std::vector<Building> cBlds;
        BuildingSpec cSpec;
        cSpec.position = Vector3{0.0f, 0.0f, 14.0f};
        cSpec.floorsOverride = 4;
        cSpec.seed = 313;
        cBlds.push_back(createBuilding(cSpec, cDs));
        cArena.addBuildingPieces(cBlds[0].pieces, cDs);
        CollapseSystem cSys(&cBlds, cDs);

        TacticalMap cMap;
        cMap.configure(&cArena, &cBlds, nullptr);

        AIRobot cTitan(cDs, nullptr, RobotClass::Titan);
        cTitan.teamId = kEnemyTeam;
        cTitan.setWorld(&cArena, &cMap);
        cTitan.setCollapseSystem(&cSys);
        cTitan.position = Vector3{0.0f, 0.0f, 0.0f};
        cTitan.yaw = 0.0f;

        PlayerRobot cPlayer(cDs, &cArena, nullptr);
        cPlayer.teamId = kPlayerTeam;
        cPlayer.position = Vector3{0.0f, 0.0f, 60.0f};
        AiTargetSnapshot cSnap{};
        cSnap.entity = &cPlayer;
        cSnap.position = cPlayer.position;
        cSnap.yaw = PI;
        cSnap.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
        cSnap.health = cPlayer.health;
        cSnap.maxHealth = cPlayer.maxHealth;
        cSnap.teamId = kPlayerTeam;
        cSnap.isPlayer = true;
        cTitan.notifyAttackedBy(&cPlayer, cPlayer.position);

        bool collapsedImmediately = false;
        for (int f = 0; f < 240; ++f) {
            cTitan.update(kSmokeDelta, {cSnap});
            if (cBlds[0].collapsedFloors[0] != 0) {
                bool upperFalling = true;
                for (const auto& p : cBlds[0].pieces) {
                    if (p && p->health > 0.0f && p->floorIndex > 0 &&
                        p->state == PieceState::Standing) {
                        upperFalling = false;
                        break;
                    }
                }
                collapsedImmediately = upperFalling;
                break;
            }
        }
        titanWalkCollapseInstantOk = collapsedImmediately;
    }
    passed = passed && titanArtillerySafeReposOk && titanArtilleryCloseReposOk &&
             titanWalkCollapseInstantOk;
    TraceLog(LOG_INFO,
             "titan-artillery-collapse-smoke: canopyRepos=%d closeRepos=%d instantCollapse=%d",
             titanArtillerySafeReposOk, titanArtilleryCloseReposOk,
             titanWalkCollapseInstantOk);

    // --- Shoulder-Mounted 3-Cell Homing Missile Launcher + Weapons Lock ------
    // Verifies:
    //  1) SR2 mounts missile pod on spare Left shoulder, SR1 on spare Right shoulder.
    //  2) 30% of SR1/SR2 AI in New Game (Survival) carry it; 100% of Skirmish AI carry it.
    //  3) 1.0s lock-on required before MMB fires; losing reticle drops lock unless
    //     re-acquired for >= 1.0s within the grace window.
    //  4) Fires 3 homing missiles at a time up to 500u range, launching forward
    //     horizontally or arcing upward over buildings based on aim pitch.
    //  5) AI robots follow the same 3.0s lock rule and fire 3-missile salvos.
    //  6) HUD projects the red tracking square + weapons lock meter underneath.
    bool mslMountsOk = false;
    bool mslDistOk = false;
    bool mslLockRulesOk = false;
    bool mslSalvoRangeHudOk = false;
    bool mslArcOverBldOk = false;
    bool mslAiFireOk = false;
    {
        // 1. Player SR1 & SR2 spare-shoulder mounts + New Game 0% enemy AI vs Skirmish 100%.
        Game survGame(MatchConfig::survival(kMaxSurvivalAiRobots, StarterMech::SR2));
        survGame.smokeMode = true;
        MatchConfig sr1DuelCfg = MatchConfig::duel();
        sr1DuelCfg.starterMech = StarterMech::SR1;
        Game sr1Game(sr1DuelCfg);
        sr1Game.smokeMode = true;
        Game teamGame(MatchConfig::team(2, 2));
        teamGame.smokeMode = true;

        mslMountsOk =
            survGame.mechLoadout.leftShoulder() == ItemId::ShoulderMissilePod &&
            survGame.mechLoadout.rightShoulder() == ItemId::ShoulderRocketPod &&
            survGame.player.rig.hasShoulderMissile(false) &&
            !survGame.player.rig.hasShoulderMissile(true) &&
            sr1Game.mechLoadout.rightShoulder() == ItemId::ShoulderMissilePod &&
            sr1Game.mechLoadout.leftShoulder() == ItemId::ShoulderRocketPod &&
            sr1Game.player.rig.hasShoulderMissile(true) &&
            !sr1Game.player.rig.hasShoulderMissile(false);

        int survEnemyTotal = 0;
        int survEnemyWithMsl = 0;
        for (const auto& bot : survGame.aiRobots) {
            if (bot->teamId != kPlayerTeam) {
                ++survEnemyTotal;
                if (bot->hasShoulderMissile()) ++survEnemyWithMsl;
            }
        }
        bool allDuelHaveMsl = !sr1Game.aiRobots.empty();
        for (const auto& bot : sr1Game.aiRobots) {
            if (!bot->hasShoulderMissile()) allDuelHaveMsl = false;
        }
        bool allTeamHaveMsl = !teamGame.aiRobots.empty();
        for (const auto& bot : teamGame.aiRobots) {
            if (!bot->hasShoulderMissile()) allTeamHaveMsl = false;
        }
        mslDistOk = survEnemyTotal >= 10 && survEnemyWithMsl == 0 &&
                    allDuelHaveMsl && allTeamHaveMsl;

        // 2. Exact MissileLockTracker rules (1.0s lock, 1.0s re-acquire within grace, loss if < 1s).
        {
            Damageable dummyA, dummyB;
            MissileLockTracker tr;
            // Hold reticle on dummyA for 0.35s -> NOT locked yet.
            for (int f = 0; f < 21; ++f) tr.update(kSmokeDelta, &dummyA, true);
            const bool notEarly = tr.isActive() && !tr.isLocked() && tr.lockFraction() > 0.65f;
            // Hold 0.20s more (total 0.55s) -> LOCKED!
            for (int f = 0; f < 12; ++f) tr.update(kSmokeDelta, &dummyA, true);
            const bool lockedAt1s = tr.isLocked() && tr.lockFraction() >= 0.999f;

            // Leave target for 1.2s, then return for >= 1.05s within grace -> lock PRESERVED!
            for (int f = 0; f < 72; ++f) tr.update(kSmokeDelta, nullptr, true);
            const bool inGrace = tr.losingLock && tr.isLocked();
            for (int f = 0; f < 64; ++f) tr.update(kSmokeDelta, &dummyA, true);
            const bool savedBy1s = tr.isLocked() && !tr.losingLock;

            // Leave target for 1.8s, briefly graze for 0.4s (< 1.0s), then leave for 1.2s -> LOST!
            for (int f = 0; f < 108; ++f) tr.update(kSmokeDelta, nullptr, true);
            for (int f = 0; f < 24; ++f) tr.update(kSmokeDelta, &dummyA, true);
            for (int f = 0; f < 72; ++f) tr.update(kSmokeDelta, nullptr, true);
            const bool lostUnder1s = !tr.isLocked() && !tr.isActive();

            // Fresh acquire on dummyB works cleanly in 1.0s.
            for (int f = 0; f < 64; ++f) tr.update(kSmokeDelta, &dummyB, true);
            const bool lockedB = tr.isLocked() && tr.target == &dummyB;
            mslLockRulesOk = notEarly && lockedAt1s && inGrace && savedBy1s &&
                             lostUnder1s && lockedB;
        }

        // 3. Player lock-on HUD (red square + lock meter), MMB 3-missile salvo, 500u range!
        {
            Game mGame(MatchConfig::duel());
            mGame.smokeMode = true;
            // Park extra bots out of sight; place target #0 cleanly 420u away on flat sky lane
            // (testing > 350u rifle range and <= 500u missile range!).
            for (size_t i = 1; i < mGame.aiRobots.size(); ++i) {
                mGame.aiRobots[i]->position = Vector3{0.0f, 0.0f, -520.0f};
                mGame.aiRobots[i]->rig.position = mGame.aiRobots[i]->position;
            }
            AIRobot* tgt = mGame.aiRobots[0].get();
            // Elevated clear-sky test lane (y=120) so no city buildings interfere with 420u LOS.
            mGame.player.position = Vector3{0.0f, 120.0f, -180.0f};
            mGame.player.rig.position = mGame.player.position;
            mGame.player.yaw = 0.0f;
            mGame.player.rig.yaw = 0.0f;
            mGame.player.rig.pelvisYaw = 0.0f;
            mGame.cameraController.firstPerson = true;
            mGame.cameraController.yaw = 0.0f;
            mGame.cameraController.pitch = 0.0f;

            // First confirm target at 540u (> 500u max range) CANNOT acquire lock.
            tgt->position = Vector3{0.0f, 120.0f, 360.0f};
            tgt->rig.position = tgt->position;
            mGame.cameraController.syncTransformAndAim();
            for (int f = 0; f < 30; ++f) mGame.updatePlayerMissileLock(kSmokeDelta);
            const bool blockedPast500 = !mGame.playerMissileLock().isActive();

            // Move target to 420u (inside 500u range), hold reticle on it for 1.1s.
            tgt->position = Vector3{0.0f, 120.0f, 240.0f};
            tgt->rig.position = tgt->position;
            mGame.cameraController.syncTransformAndAim();
            // Cannot fire before lock completes.
            mGame.updatePlayerMissileLock(kSmokeDelta);
            const bool blockedBeforeLock = !mGame.firePlayerMissiles();
            for (int f = 0; f < 66; ++f) {
                mGame.cameraController.syncTransformAndAim();
                mGame.updatePlayerMissileLock(kSmokeDelta);
            }
            mGame.updateHud();
            const HudMissileLock& hLock = mGame.hud.missileLock();
            const bool hudLockOk =
                hLock.equipped && hLock.active && hLock.locked && hLock.onScreen &&
                hLock.lockFrac >= 0.99f && hLock.distance > 400.0f && hLock.distance <= 500.0f;

            // Capture screenshot of the red tracking square + weapons lock meter on a closer
            // target (42u away on the street) so visual verification is crystal clear!
            {
                const Vector3 savedP = mGame.player.position;
                const Vector3 savedT = tgt->position;
                mGame.player.position = Vector3{0.0f, 0.0f, -20.0f};
                mGame.player.rig.position = mGame.player.position;
                tgt->position = Vector3{0.0f, 0.0f, 22.0f};
                tgt->rig.position = tgt->position;
                mGame.cameraController.syncTransformAndAim();
                mGame.updateHud();
                mGame.lighting.update(kSmokeDelta);
                mGame.draw();
                mGame.draw();
                TakeScreenshot("smoke-missile-lock.png");
                mGame.player.position = savedP;
                mGame.player.rig.position = savedP;
                tgt->position = savedT;
                tgt->rig.position = savedT;
                mGame.cameraController.syncTransformAndAim();
            }

            // Fire via middle-mouse trigger -> spawns 3 homing missiles pointing horizontally!
            const float hpBefore = tgt->totalPartsHealth() + mGame.damageSystem.getShield(*tgt);
            mGame.input.setMissileState(true);
            const bool fired = mGame.firePlayerMissiles();
            mGame.input.setMissileState(false);
            const int spawnedCount = mGame.rocketSystem.homingMissileCount();
            const RocketSystem::RocketState m0 = mGame.rocketSystem.rocketState(0);
            const bool horizLaunchOk =
                m0.isHomingMissile && m0.velocity.z > 60.0f && std::fabs(m0.velocity.y) < 12.0f;

            // Step RocketSystem up to 8s so the 3-missile salvo homes across 420u and hits!
            for (int f = 0; f < 480; ++f) {
                mGame.rocketSystem.update(kSmokeDelta);
                if (mGame.rocketSystem.homingMissileCount() == 0) break;
            }
            const float hpAfter = tgt->totalPartsHealth() + mGame.damageSystem.getShield(*tgt);
            const bool hitAt420u = hpAfter < hpBefore - 15.0f;

            mslSalvoRangeHudOk = blockedPast500 && blockedBeforeLock && hudLockOk &&
                                 fired && spawnedCount == 3 && horizLaunchOk && hitAt420u;
        }

        // 4. Upward aim-angle arc clears a tall intervening building and hits target behind it!
        {
            DamageSystem aDs;
            Arena aArena(400.0f);
            BuildingSpec wallSpec{};
            wallSpec.position = Vector3{0.0f, 0.0f, 24.0f};
            wallSpec.floorsOverride = 3;  // ~13u tall building right between shooter and target
            wallSpec.yaw = 0.0f;
            wallSpec.seed = 42u;
            std::vector<Building> aBlds;
            aBlds.push_back(createBuilding(wallSpec, aDs));
            aArena.addBuildingPieces(aBlds[0].pieces, aDs);
            const float bldTopY = aBlds[0].boundsMax.y;

            RocketSystem aRockets(aDs, &aArena, nullptr, nullptr);
            PlayerRobot shooter(aDs, &aArena, nullptr);
            shooter.position = Vector3{0.0f, 0.0f, 0.0f};
            shooter.rig.position = shooter.position;
            shooter.rig.setShoulderMissiles(false, true);

            AIRobot targetBot(aDs, nullptr, RobotClass::Standard);
            targetBot.teamId = kEnemyTeam;
            targetBot.position = Vector3{0.0f, 0.0f, 76.0f};
            targetBot.rig.position = targetBot.position;
            const float hpBefore = targetBot.totalPartsHealth() + aDs.getShield(targetBot);

            // Pitch up ~50 deg to loft the 3-missile salvo cleanly over the building!
            constexpr float kUpPitch = 0.88f;
            const Vector3 loftDir{0.0f, std::sin(kUpPitch), std::cos(kUpPitch)};
            Vector3 origins[3] = {
                shooter.rig.missileMuzzleWorld(false, 0),
                shooter.rig.missileMuzzleWorld(false, 1),
                shooter.rig.missileMuzzleWorld(false, 2),
            };
            const bool loftFired = aRockets.fireMissileSalvo(
                origins, loftDir, &shooter, &targetBot,
                Vector3{0.0f, targetBot.build().torsoTopY, 76.0f},
                targetBot.build().torsoTopY, true);
            float peakY = 0.0f;
            for (int f = 0; f < 300; ++f) {
                aRockets.update(kSmokeDelta);
                for (int i = 0; i < aRockets.rocketCount(); ++i) {
                    peakY = std::max(peakY, aRockets.rocketState(i).position.y);
                }
                if (aRockets.homingMissileCount() == 0) break;
            }
            const float hpAfter = targetBot.totalPartsHealth() + aDs.getShield(targetBot);
            mslArcOverBldOk = loftFired && peakY > bldTopY + 3.0f && hpAfter < hpBefore - 15.0f;
        }

        // 5. AI robot equipped with shoulder missiles acquires 1.0s lock and fires 3 missiles!
        {
            DamageSystem aiDs;
            Arena aiArena(400.0f);
            TacticalMap aiMap;
            aiMap.configure(&aiArena, nullptr, nullptr);
            AIRobot mslAi(aiDs, nullptr, RobotClass::Standard);
            mslAi.teamId = kEnemyTeam;
            mslAi.setWorld(&aiArena, &aiMap);
            mslAi.rig.setShoulderMissiles(false, true);
            mslAi.position = Vector3{0.0f, 0.0f, 0.0f};
            mslAi.yaw = 0.0f;
            mslAi.rig.position = mslAi.position;
            mslAi.rig.yaw = 0.0f;

            PlayerRobot targetP(aiDs, &aiArena, nullptr);
            targetP.teamId = kPlayerTeam;
            targetP.position = Vector3{0.0f, 0.0f, 80.0f};
            AiTargetSnapshot pSnap{};
            pSnap.entity = &targetP;
            pSnap.position = targetP.position;
            pSnap.yaw = PI;
            pSnap.health = targetP.health;
            pSnap.maxHealth = targetP.maxHealth;
            pSnap.teamId = kPlayerTeam;
            pSnap.isPlayer = true;
            pSnap.torsoHeight = targetP.rig.build().torsoTopY;
            mslAi.notifyAttackedBy(&targetP, targetP.position);

            int aiSalvoEvents = 0;
            bool aiLockedBefore1s = false;
            mslAi.onFireMissile([&](const AIRobot::MissileLaunchEvent& ev) {
                if (ev.target == &targetP) ++aiSalvoEvents;
            });
            for (int f = 0; f < 120; ++f) {
                mslAi.update(kSmokeDelta, {pSnap});
                if (f < 24 && aiSalvoEvents > 0) aiLockedBefore1s = true;
                if (aiSalvoEvents > 0) break;
            }
            mslAiFireOk = !aiLockedBefore1s && aiSalvoEvents >= 1;
        }
    }
    passed = passed && mslMountsOk && mslDistOk && mslLockRulesOk &&
             mslSalvoRangeHudOk && mslArcOverBldOk && mslAiFireOk;
    TraceLog(LOG_INFO,
             "shoulder-missile-smoke: mounts=%d dist=%d lockRules=%d salvoRangeHud=%d arcBld=%d aiFire=%d",
             mslMountsOk, mslDistOk, mslLockRulesOk, mslSalvoRangeHudOk,
             mslArcOverBldOk, mslAiFireOk);

    // --- Shipping Containers (Open City/Yard + 3 Unopened Factory Crates),
    //     Steel (2x Scrap Cost), and Upgraded Mk-II Weapons -------------------
    bool scOpenScatterOk = false;
    bool scFactoryLootOk = false;
    bool scSteelDoubleOk = false;
    bool scMk2WeaponsOk = false;
    bool scSaveLoadOk = false;
    {
        Game scGame(MatchConfig::survival(kMaxSurvivalAiRobots, StarterMech::SR2));
        scGame.smokeMode = true;

        // 1. Open shipping containers scattered around empty city areas AND factory yard.
        const auto& allC = scGame.shippingContainers.containers();
        bool cityClearOfBlds = true;
        for (const auto& c : allC) {
            if (c.isLootable || c.inWeaponsFactory) continue;
            for (const BuildingSpec& b : scGame.cityLayout.buildings) {
                const float dx = c.position.x - b.position.x;
                const float dz = c.position.z - b.position.z;
                if (dx * dx + dz * dz < 8.0f * 8.0f) {
                    cityClearOfBlds = false;
                    break;
                }
            }
        }
        scOpenScatterOk =
            scGame.shippingContainers.openCityCount() >= 20 &&
            scGame.shippingContainers.openFactoryYardCount() >= 6 &&
            cityClearOfBlds;

        // 2. Verify 3 unopened factory containers (1 per building: Handgun, Rifle, Rocket),
        //    each inside its building footprint holding 1.0t Steel + matching Mk-II weapon.
        int foundBuildings[3] = {0, 0, 0};
        bool lootDefsOk = (scGame.shippingContainers.factoryLootableCount() == 3);
        Vector3 lootPositions[3]{};
        for (const auto& c : allC) {
            if (!c.isLootable || c.lootZone != ShippingContainerSystem::LootZone::WeaponsFactory) continue;
            if (c.factoryBuildingIdx < 0 || c.factoryBuildingIdx > 2) {
                lootDefsOk = false;
                continue;
            }
            const int bi = c.factoryBuildingIdx;
            ++foundBuildings[bi];
            lootPositions[bi] = c.position;
            const auto& fp = scGame.weaponsFactory.facilityFootprints()[static_cast<size_t>(bi)];
            const bool insideBld =
                c.position.x > fp.minXZ.x && c.position.x < fp.maxXZ.x &&
                c.position.z > fp.minXZ.y && c.position.z < fp.maxXZ.y;
            const ItemId expectedWep =
                (bi == 0) ? ItemId::LaserPistolMk2
                          : ((bi == 1) ? ItemId::LaserRifleMk2 : ItemId::ShoulderRocketPodMk2);
            if (!insideBld || c.opened || std::fabs(c.steelRemainingTons - 1.0f) > 1e-3f ||
                c.weaponItem != expectedWep || c.weaponTaken) {
                lootDefsOk = false;
            }
        }
        lootDefsOk = lootDefsOk && foundBuildings[0] == 1 && foundBuildings[1] == 1 &&
                     foundBuildings[2] == 1;

        // Capture screenshot of the unopened Handgun Factory container + [E] prompt,
        // then walk up and loot all 3 factory containers with [E]!
        scGame.player.position = Vector3{lootPositions[0].x + 9.5f, 0.0f, lootPositions[0].z};
        scGame.player.rig.position = scGame.player.position;
        scGame.player.yaw = -PI * 0.5f;  // face -X toward the crate doors
        scGame.player.rig.yaw = scGame.player.yaw;
        scGame.cameraController.firstPerson = true;
        scGame.cameraController.yaw = -PI * 0.5f;
        scGame.cameraController.pitch = -0.10f;
        scGame.cameraController.syncTransformAndAim();
        scGame.hud.setPointerLocked(true);
        scGame.updateHud();
        scGame.lighting.update(kSmokeDelta);
        scGame.draw();
        scGame.draw();
        TakeScreenshot("smoke-factory-crate.png");

        bool allOpened = true;
        for (int bi = 0; bi < 3; ++bi) {
            const Vector3 approach{lootPositions[bi].x + 8.5f, 0.0f, lootPositions[bi].z};
            std::string msg;
            if (!scGame.shippingContainers.tryInteract(approach, scGame.inventory, &msg, &scGame.lighting)) {
                allOpened = false;
            }
        }
        scGame.shippingContainers.update(1.0f);  // doors swing fully open
        scFactoryLootOk =
            lootDefsOk && allOpened &&
            std::fabs(scGame.inventory.totalWeightOf(ItemId::Steel) - 3.0f) < 1e-3f &&
            scGame.inventory.totalWeightOf(ItemId::LaserPistolMk2) > 0.35f &&
            scGame.inventory.totalWeightOf(ItemId::LaserRifleMk2) > 0.75f &&
            scGame.inventory.totalWeightOf(ItemId::ShoulderRocketPodMk2) > 0.95f;

        // 3. Steel counts as DOUBLE toward scrap metal costs (3.0t Steel == 6.0t scrap value;
        //    repairing a 5.0t damaged Repair Bay leaves exactly 0.5t Steel == 1.0t scrap eq!).
        const float eqBefore = scGame.inventory.effectiveScrapValueTons();
        const bool bayRepairedWithSteel =
            scGame.repairBays.repairDamagedBay(0, scGame.inventory, &scGame.lighting);
        const float steelLeft = scGame.inventory.totalWeightOf(ItemId::Steel);
        const float eqAfter = scGame.inventory.effectiveScrapValueTons();
        scSteelDoubleOk =
            std::fabs(eqBefore - 6.0f) < 1e-3f &&
            bayRepairedWithSteel &&
            !scGame.repairBays.bays()[0].damaged &&
            std::fabs(steelLeft - 0.5f) < 1e-3f &&
            std::fabs(eqAfter - 1.0f) < 1e-3f;

        // 4. Upgraded Mk-II weapons have better stats & fire with upgraded stats!
        const ItemDef& p1 = Inventory::itemDef(ItemId::LaserPistol);
        const ItemDef& p2 = Inventory::itemDef(ItemId::LaserPistolMk2);
        const ItemDef& r1 = Inventory::itemDef(ItemId::LaserRifle);
        const ItemDef& r2 = Inventory::itemDef(ItemId::LaserRifleMk2);
        const ItemDef& k1 = Inventory::itemDef(ItemId::ShoulderRocketPod);
        const ItemDef& k2 = Inventory::itemDef(ItemId::ShoulderRocketPodMk2);
        const bool defsBetter =
            p2.weaponDamage > p1.weaponDamage && p2.weaponRange > p1.weaponRange &&
            p2.weaponEnergyUse < p1.weaponEnergyUse &&
            r2.weaponDamage > r1.weaponDamage && r2.weaponRange > r1.weaponRange &&
            r2.weaponEnergyUse < r1.weaponEnergyUse &&
            k2.weaponDamage > k1.weaponDamage && k2.weaponRange > k1.weaponRange &&
            RocketSystem::kMk2Cooldown < RocketSystem::kCooldown;

        // Equip Mk-II Rail Rifle & Mk-II Siege Rocket from inventory and verify combat stats!
        int mk2RifleSlot = -1;
        int mk2RocketSlot = -1;
        for (int s = 0; s < Inventory::kSlotCount; ++s) {
            const ItemId sid = scGame.inventory.slots()[static_cast<size_t>(s)].id;
            if (sid == ItemId::LaserRifleMk2) mk2RifleSlot = s;
            if (sid == ItemId::ShoulderRocketPodMk2) mk2RocketSlot = s;
        }
        const bool eqMk2Rifle =
            mk2RifleSlot >= 0 &&
            scGame.mechLoadout.equipFromInventorySlot(
                mk2RifleSlot, MechLoadout::Slot::LeftHand, scGame.inventory);
        const bool eqMk2Rocket =
            mk2RocketSlot >= 0 &&
            scGame.mechLoadout.equipFromInventorySlot(
                mk2RocketSlot, MechLoadout::Slot::RightShoulder, scGame.inventory);
        scGame.mechLoadout.syncToRobot(scGame.player);
        scGame.rocketSystem.setRocketPodUpgraded(scGame.mechLoadout.hasMk2ShoulderRocket());

        // Fire Mk-II Rail Rifle at a 390u sky target (beyond 350u stock rifle, inside 420u Mk-II!).
        scGame.player.position = Vector3{0.0f, 130.0f, 0.0f};
        scGame.player.rig.position = scGame.player.position;
        scGame.player.yaw = 0.0f;
        scGame.player.rig.yaw = 0.0f;
        scGame.player.rig.aimArms(0.0f, 1.0f);
        BuildingPiece farMk2Target;
        farMk2Target.type = PieceType::WallPanel;
        farMk2Target.center = Vector3{0.0f, 135.0f, 390.0f};
        farMk2Target.half = Vector3{10.0f, 10.0f, 1.0f};
        farMk2Target.health = farMk2Target.maxHealth = 100.0f;
        farMk2Target.baseColor = WHITE;
        scGame.damageSystem.registerEntity(farMk2Target);
        const Vector3 farAim{0.0f, 135.0f, 390.0f};
        scGame.firePlayerVolley(&farAim);
        const bool mk2RifleHit390 = std::fabs(farMk2Target.health - (100.0f - r2.weaponDamage)) < 1e-2f;
        const bool mk2RocketStatOk =
            scGame.mechLoadout.hasMk2ShoulderRocket() &&
            std::fabs(scGame.rocketSystem.activeCooldown() - RocketSystem::kMk2Cooldown) < 1e-3f;
        scMk2WeaponsOk = defsBetter && eqMk2Rifle && eqMk2Rocket &&
                         mk2RifleHit390 && mk2RocketStatOk;

        // 5. Save/Load persistence of looted containers, Steel, and equipped Mk-II weapons!
        const std::string scSaveDir = "saves_containers_smoke";
        const GameSaveData scSnap = scGame.captureSaveData();
        GameSaveData scReloaded{};
        if (SaveSystem::saveToSlot(0, scSnap, scSaveDir) &&
            SaveSystem::loadFromSlot(0, scReloaded, scSaveDir)) {
            Game loadedSc(scReloaded.config);
            loadedSc.smokeMode = true;
            loadedSc.applySaveData(scReloaded);
            const auto states = loadedSc.shippingContainers.captureLootStates();
            bool allLootedSaved = (states.size() >= 3);
            for (size_t si = 0; si < 3 && si < states.size(); ++si) { const auto& st = states[si];
                if (!st.opened || st.steelRemainingTons > 1e-3f || !st.weaponTaken) {
                    allLootedSaved = false;
                }
            }
            scSaveLoadOk =
                allLootedSaved &&
                std::fabs(loadedSc.inventory.totalWeightOf(ItemId::Steel) - 0.5f) < 1e-3f &&
                loadedSc.mechLoadout.leftHand() == ItemId::LaserRifleMk2 &&
                loadedSc.mechLoadout.rightShoulder() == ItemId::ShoulderRocketPodMk2;
        }
        std::error_code ec;
        std::filesystem::remove_all(scSaveDir, ec);
    }
    passed = passed && scOpenScatterOk && scFactoryLootOk && scSteelDoubleOk &&
             scMk2WeaponsOk && scSaveLoadOk;
    TraceLog(LOG_INFO,
             "shipping-containers-steel-smoke: openScatter=%d factoryLoot=%d steel2x=%d mk2Weapons=%d saveLoad=%d",
             scOpenScatterOk, scFactoryLootOk, scSteelDoubleOk, scMk2WeaponsOk, scSaveLoadOk);

    // --- Basement 60% Fewer Pillars + East Ally Side Room + Half-Finished SR2
    //     Assembly Terminal + Allied Companion AI (Follow / Sentry / Return) ---
    bool afPillarsAndRoomOk = false;
    bool afHalfFinishedOk = false;
    bool afTerminalWarningOk = false;
    bool afFollowAndAttackOk = false;
    bool afSentryModeOk = false;
    bool afReturnAndDockOk = false;
    bool afSaveLoadOk = false;
    {
        Game afGame(MatchConfig::survival());
        afGame.smokeMode = true;
        const BasementSpec& b = afGame.cityLayout.basement;

        // 1. 60% fewer main basement pillars (40 -> 16) + East Ally Side Room
        //    matching the North side room footprint (88u x 64u) right nearby.
        const float northW = b.sideRoomMaxX - b.sideRoomMinX;
        const float northD = b.sideRoomMaxZ - b.sideRoomMinZ;
        const float eastW  = b.allyRoomMaxZ - b.allyRoomMinZ;
        const float eastD  = b.allyRoomMaxX - b.allyRoomMinX;
        afPillarsAndRoomOk =
            b.enabled && b.hasAllySideRoom &&
            b.pillars.size() == 13 &&
            std::fabs(northW - eastW) < 0.5f &&
            std::fabs(northD - eastD) < 0.5f &&
            afGame.arena.inBasementAllySideRoom(b.allyFactoryPos.x, b.allyFactoryPos.z);

        // 2. Half-finished SR2 starts with ONLY 1 Leg (LeftLeg), Torso, and Head.
        const RobotRig& drig = afGame.allyFactory.displayRig();
        afHalfFinishedOk =
            afGame.allyFactory.enabled() &&
            !afGame.allyFactory.isPoweredUp() &&
            afGame.allyFactory.slotItem(AllyFactorySystem::Slot::Head) == ItemId::PartHead &&
            afGame.allyFactory.slotItem(AllyFactorySystem::Slot::Torso) == ItemId::PartTorso &&
            afGame.allyFactory.slotItem(AllyFactorySystem::Slot::LeftLeg) == ItemId::PartLeg &&
            afGame.allyFactory.slotItem(AllyFactorySystem::Slot::RightLeg) == ItemId::None &&
            afGame.allyFactory.slotItem(AllyFactorySystem::Slot::LeftArm) == ItemId::None &&
            afGame.allyFactory.slotItem(AllyFactorySystem::Slot::RightArm) == ItemId::None &&
            afGame.allyFactory.slotItem(AllyFactorySystem::Slot::Reactor) == ItemId::None &&
            !drig.partHidden[static_cast<int>(RobotPart::Head)] &&
            !drig.partHidden[static_cast<int>(RobotPart::Torso)] &&
            !drig.partHidden[static_cast<int>(RobotPart::LegL)] &&
            drig.partHidden[static_cast<int>(RobotPart::LegR)] &&
            drig.partHidden[static_cast<int>(RobotPart::ArmL)] &&
            drig.partHidden[static_cast<int>(RobotPart::ArmR)];

        // Capture screenshot of the East Ally Side Room factory bay holding the
        // half-finished 1-leg SR2 upright with overhead cables & stabilizer clamps!
        afGame.player.position = Vector3{b.allyFactoryPos.x - 16.0f, b.floorY, b.allyFactoryPos.z - 8.0f};
        afGame.player.rig.position = afGame.player.position;
        afGame.player.yaw = std::atan2(b.allyFactoryPos.x - afGame.player.position.x,
                                       b.allyFactoryPos.z - afGame.player.position.z);
        afGame.player.rig.yaw = afGame.player.yaw;
        afGame.cameraController.firstPerson = true;
        afGame.cameraController.yaw = afGame.player.yaw;
        afGame.cameraController.pitch = 0.04f;
        afGame.cameraController.syncTransformAndAim();
        afGame.hud.setPointerLocked(true);
        afGame.lighting.update(kSmokeDelta);
        afGame.refreshFixtureLights(afGame.camera.position);
        afGame.updateHeadlights();
        afGame.updateHud();
        afGame.draw();
        afGame.draw();
        TakeScreenshot("smoke-ally-factory.png");

        // 3. Cannot power up while missing core parts; collect spare parts cache
        //    from the workshop crate, open CRT Assembly Terminal (capture screenshot),
        //    install the 4 missing core parts -> missing optional parts warning triggers ->
        //    confirmPowerUp() succeeds!
        const auto blockedAct = afGame.allyFactory.requestPowerUp();
        const bool blockedWhenMissingCore =
            !afGame.allyFactory.canPowerUp() &&
            blockedAct == AllyFactorySystem::UiAction::None &&
            !afGame.allyFactory.isWarningOpen();

        // Trip 1: collect heavy Leg (5t/5 slots) + Arm (4t/4 slots) + JumpJets (1t/1 slot) = 10t/10 slots!
        const bool gotParts1 = afGame.allyFactory.collectSparePartsCache(afGame.inventory);
        afGame.allyFactory.openTerminal();
        afGame.inventory.setOpen(true);
        afGame.draw();
        afGame.draw();
        TakeScreenshot("smoke-ally-terminal.png");

        const auto findInvSlot = [&](ItemId id) -> int {
            for (int s = 0; s < Inventory::kSlotCount; ++s) {
                const auto& sl = afGame.inventory.slots()[static_cast<size_t>(s)];
                if (sl.id == id && !sl.isContinuation()) return s;
            }
            return -1;
        };
        const bool instLeg = afGame.allyFactory.installFromInventorySlot(
            findInvSlot(ItemId::PartLeg), AllyFactorySystem::Slot::RightLeg, afGame.inventory);
        const bool instArmL = afGame.allyFactory.installFromInventorySlot(
            findInvSlot(ItemId::PartArm), AllyFactorySystem::Slot::LeftArm, afGame.inventory);
        // Trip 2: collect remaining Arm (4t/4 slots) + Reactor (4t/4 slots) = 8t/8 slots!
        const bool gotParts2 = afGame.allyFactory.collectSparePartsCache(afGame.inventory);
        const bool instArmR = afGame.allyFactory.installFromInventorySlot(
            findInvSlot(ItemId::PartArm), AllyFactorySystem::Slot::RightArm, afGame.inventory);
        const bool instReactor = afGame.allyFactory.installFromInventorySlot(
            findInvSlot(ItemId::PartReactor), AllyFactorySystem::Slot::Reactor, afGame.inventory);

        const bool readyAfterCore = afGame.allyFactory.canPowerUp() &&
                                    afGame.allyFactory.hasMissingOptionalParts();
        const auto warnAct = afGame.allyFactory.requestPowerUp();
        const bool warningOpened =
            warnAct == AllyFactorySystem::UiAction::None && afGame.allyFactory.isWarningOpen();
        const auto confirmAct = afGame.allyFactory.confirmPowerUp();
        afTerminalWarningOk =
            blockedWhenMissingCore && gotParts1 && gotParts2 &&
            instLeg && instArmL && instArmR && instReactor &&
            readyAfterCore && warningOpened &&
            confirmAct == AllyFactorySystem::UiAction::PowerUpAlly;

        // Also equip a pair of Laser Pistols so the powered-up ally can shoot targets!
        afGame.inventory.addItem(ItemId::LaserPistol, Inventory::itemDef(ItemId::LaserPistol).unitWeightTons);
        afGame.inventory.addItem(ItemId::LaserPistol, Inventory::itemDef(ItemId::LaserPistol).unitWeightTons);
        (void)afGame.allyFactory.installFromInventorySlot(
            findInvSlot(ItemId::LaserPistol), AllyFactorySystem::Slot::LeftHand, afGame.inventory);
        (void)afGame.allyFactory.installFromInventorySlot(
            findInvSlot(ItemId::LaserPistol), AllyFactorySystem::Slot::RightHand, afGame.inventory);
        afGame.allyFactory.closeTerminal();
        afGame.inventory.setOpen(false);

        // 4. Power up ally -> spawns live companion SR2; verify Follow movement +
        //    attacking an enemy target in range!
        AIRobot* ally = afGame.spawnCompanionAlly(nullptr, afGame.allyFactory.factoryFacingYaw(),
                                                  AllyCommandMode::Follow);
        // Place player & ally in the wide basement hall so Follow & combat have clear LOS.
        const Vector3 allyStart{20.0f, b.floorY, 40.0f};
        ally->position = allyStart;
        ally->rig.position = allyStart;
        afGame.player.position = Vector3{20.0f, b.floorY, -25.0f};
        afGame.player.rig.position = afGame.player.position;
        for (int f = 0; f < 90; ++f) {
            afGame.frame(kSmokeDelta);
        }
        const float movedTowardPlayer = allyStart.z - ally->position.z;

        // Place a live enemy right in front of the ally and mark it as player's target!
        AIRobot* testEnemy = nullptr;
        for (const auto& bot : afGame.aiRobots) {
            if (bot->teamId == kEnemyTeam && afGame.damageSystem.isAlive(*bot) &&
                bot->build().robotClass == RobotClass::Standard) {
                testEnemy = bot.get();
                break;
            }
        }
        bool followDamagedEnemy = false;
        if (testEnemy != nullptr) {
            testEnemy->position = Vector3{20.0f, b.floorY, ally->position.z - 28.0f};
            testEnemy->rig.position = testEnemy->position;
            afGame.lastPlayerTarget_ = testEnemy;
            const float effBefore =
                testEnemy->totalPartsHealth() + afGame.damageSystem.getShield(*testEnemy);
            for (int f = 0; f < 90; ++f) {
                afGame.frame(kSmokeDelta);
            }
            const float effAfter =
                testEnemy->totalPartsHealth() + afGame.damageSystem.getShield(*testEnemy);
            followDamagedEnemy = effAfter < effBefore - 1.0f;
        }
        // Verify top-left Following Ally HUD health icon is visible in Follow mode
        // (with live sectional damage & shield readout) and capture screenshot!
        bool followHudVisibleOk = false;
        if (ally != nullptr) {
            ally->parts[static_cast<int>(RobotPart::ArmL)].health =
                ally->parts[static_cast<int>(RobotPart::ArmL)].max * 0.42f;
            ally->shield = ally->maxShield * 0.65f;
            afGame.updateHud();
            const HudFollowingAlly& fh = afGame.hud.followingAlly();
            followHudVisibleOk =
                fh.visible &&
                std::fabs(fh.shield - ally->shield) < 1.0f &&
                std::fabs(fh.parts[static_cast<int>(RobotPart::ArmL)].health -
                          ally->parts[static_cast<int>(RobotPart::ArmL)].health) < 1.0f;
            afGame.draw();
            afGame.draw();
            TakeScreenshot("smoke-ally-follow-hud.png");
        }
        afFollowAndAttackOk =
            ally != nullptr && afGame.allyFactory.isPoweredUp() &&
            ally->teamId == kPlayerTeam &&
            movedTowardPlayer > 8.0f && followDamagedEnemy && followHudVisibleOk;

        // 5. Sentry Mode: switch ally to Sentry -> top-left Follow HUD icon hides,
        //    and ally stays planted at its Sentry spot while shooting enemies in range!
        afGame.allyFactory.setCommandMode(AllyCommandMode::Sentry);
        afGame.updateHud();
        const bool sentryHidesFollowHud = !afGame.hud.followingAlly().visible;
        const Vector3 sentryAnchor = ally->position;
        afGame.player.position = Vector3{-65.0f, b.floorY, -60.0f};
        afGame.player.rig.position = afGame.player.position;
        bool sentryShotEnemy = false;
        if (testEnemy != nullptr && afGame.damageSystem.isAlive(*testEnemy)) {
            testEnemy->position = Vector3{sentryAnchor.x + 26.0f, b.floorY, sentryAnchor.z};
            testEnemy->rig.position = testEnemy->position;
            const float effBefore =
                testEnemy->totalPartsHealth() + afGame.damageSystem.getShield(*testEnemy);
            for (int f = 0; f < 75; ++f) {
                afGame.frame(kSmokeDelta);
            }
            const float effAfter =
                testEnemy->totalPartsHealth() + afGame.damageSystem.getShield(*testEnemy);
            sentryShotEnemy = effAfter < effBefore - 1.0f;
        }
        const float sentryDrift = Vector3Distance(sentryAnchor, ally->position);
        afSentryModeOk = sentryHidesFollowHud && sentryDrift < 0.5f && sentryShotEnemy;

        // 6. Return to Factory: command ally back to East Basement Ally Factory,
        //    simulate until it walks through the archway and docks automatically!
        if (testEnemy != nullptr) {
            testEnemy->position = Vector3{-240.0f, 0.0f, -240.0f};
            testEnemy->rig.position = testEnemy->position;
        }
        afGame.allyFactory.setCommandMode(AllyCommandMode::ReturningToFactory);
        for (int f = 0; f < 1400; ++f) {
            afGame.frame(kSmokeDelta);
            if (!afGame.allyFactory.isPoweredUp() && afGame.companionAi_ == nullptr) break;
        }
        // Once docked back in the factory bay, verify parts can be removed/changed again!
        const bool canEditAgain =
            !afGame.allyFactory.isPoweredUp() &&
            afGame.companionAi_ == nullptr &&
            afGame.allyFactory.removeSlotToInventory(
                AllyFactorySystem::Slot::RightHand, afGame.inventory);
        afReturnAndDockOk = canEditAgain;

        // 7. Save/Load persistence: re-install pistol, power up, save, reload, and verify!
        (void)afGame.allyFactory.installFromInventorySlot(
            findInvSlot(ItemId::LaserPistol), AllyFactorySystem::Slot::RightHand, afGame.inventory);
        AIRobot* ally2 = afGame.spawnCompanionAlly(nullptr, afGame.allyFactory.factoryFacingYaw(),
                                                   AllyCommandMode::Sentry);
        const Vector3 savedAllyPos = ally2->position;
        const std::string afSaveDir = "saves_ally_factory_smoke";
        const GameSaveData afSnap = afGame.captureSaveData();
        GameSaveData afReloaded{};
        if (SaveSystem::saveToSlot(0, afSnap, afSaveDir) &&
            SaveSystem::loadFromSlot(0, afReloaded, afSaveDir)) {
            Game loadedAf(afReloaded.config);
            loadedAf.smokeMode = true;
            loadedAf.applySaveData(afReloaded);
            afSaveLoadOk =
                loadedAf.allyFactory.isPoweredUp() &&
                loadedAf.allyFactory.commandMode() == AllyCommandMode::Sentry &&
                loadedAf.companionAi_ != nullptr &&
                Vector3Distance(loadedAf.companionAi_->position, savedAllyPos) < 0.25f &&
                loadedAf.allyFactory.slotItem(AllyFactorySystem::Slot::Reactor) == ItemId::PartReactor;
        }
        std::error_code ec;
        std::filesystem::remove_all(afSaveDir, ec);
    }
    passed = passed && afPillarsAndRoomOk && afHalfFinishedOk && afTerminalWarningOk &&
             afFollowAndAttackOk && afSentryModeOk && afReturnAndDockOk && afSaveLoadOk;
    TraceLog(LOG_INFO,
             "ally-factory-smoke: pillarsAndRoom=%d halfFinished=%d terminalWarn=%d followAttack=%d sentry=%d returnDock=%d saveLoad=%d",
             afPillarsAndRoomOk, afHalfFinishedOk, afTerminalWarningOk,
             afFollowAndAttackOk, afSentryModeOk, afReturnAndDockOk, afSaveLoadOk);

    // --- Head-Kill Cracked Torso Glowing Reactor + 3s Crouch Power Charge
    //     (+30% Lv1 Orange Glow / +60% Lv2 Purple Glow for Lasers, Rockets, Missiles) ---
    bool rcHeadKillReactorOk = false;
    bool rcPlayerLaserLv1Lv2Ok = false;
    bool rcRocketMissileOk = false;
    bool rcAiCrouchChargeOk = false;
    bool rcDurationSaveOk = false;
    {
        Game rcGame(MatchConfig::survival());
        rcGame.smokeMode = true;

        // Collect 18 Standard/Heavy enemy robots for head-kill reactor spawning + 1 for torso kill
        // + 1 living enemy for AI crouch-charging test.
        std::vector<AIRobot*> victims;
        AIRobot* torsoVictim = nullptr;
        AIRobot* aiCharger = nullptr;
        for (const auto& bot : rcGame.aiRobots) {
            if (bot->teamId != kEnemyTeam || !rcGame.damageSystem.isAlive(*bot)) continue;
            if (bot->build().robotClass != RobotClass::Standard &&
                bot->build().robotClass != RobotClass::Heavy) {
                continue;
            }
            if (torsoVictim == nullptr) {
                torsoVictim = bot.get();
            } else if (aiCharger == nullptr) {
                aiCharger = bot.get();
            } else if (victims.size() < 18) {
                victims.push_back(bot.get());
            }
        }

        // 1. Torso kill MUST fling an EjectedReactor power-charge pickup out of the
        //    destroyed torso onto the ground, AND head kills MUST expose a random
        //    Green (Laser), Orange (Rocket), or Red (Missile) reactor!
        const size_t wrecksBefore = rcGame.salvageSystem.wrecks().size();
        const Vector3 torsoVictimPos =
            rcGame.tacticalMap.snapToWalkable(Vector3{-180.0f, 0.0f, 218.0f})
                .value_or(Vector3{-180.0f, 0.0f, 218.0f});
        if (torsoVictim != nullptr) {
            torsoVictim->position = Vector3{torsoVictimPos.x, 0.0f, torsoVictimPos.z};
            torsoVictim->rig.position = torsoVictim->position;
            torsoVictim->yaw = 0.0f;
            torsoVictim->rig.yaw = 0.0f;
            rcGame.damageSystem.applyDamage(*torsoVictim, 1.0e6f, torsoVictim->position,
                                            RobotPart::Torso);
        }
        for (int f = 0; f < 180; ++f) {
            rcGame.salvageSystem.update(kSmokeDelta, &rcGame.arena);
        }
        bool torsoEjectedReactorOk = false;
        Vector3 ejectedReactorPos{};
        if (rcGame.salvageSystem.wrecks().size() > wrecksBefore &&
            rcGame.salvageSystem.wrecks()[wrecksBefore].reactorType != ReactorChargeType::None) {
            for (const auto& p : rcGame.salvageSystem.pieces()) {
                if (p.wreckIndex == wrecksBefore &&
                    p.kind == SalvageSystem::PieceKind::EjectedReactor &&
                    p.settled && distanceXz(p.position, torsoVictimPos) > 2.5f) {
                    ejectedReactorPos = p.position;
                    const auto spot = rcGame.salvageSystem.findReactorUnderRobot(
                        Vector3{p.position.x, p.position.y - p.restRadius, p.position.z},
                        rcGame.player.rig.build().radius);
                    torsoEjectedReactorOk =
                        spot.has_value() && spot->wreckIndex == wrecksBefore;
                    break;
                }
            }
        }
        // Deterministically test crouching over the torso-ejected reactor for 3s -> power charge!
        if (torsoEjectedReactorOk) {
            rcGame.salvageSystem.setWreckReactorType(wrecksBefore, ReactorChargeType::Laser, false);
            rcGame.player.position = Vector3{ejectedReactorPos.x, 0.0f, ejectedReactorPos.z - 5.5f};
            rcGame.player.rig.position = rcGame.player.position;
            rcGame.player.yaw = 0.0f;
            rcGame.player.rig.yaw = 0.0f;
            rcGame.cameraController.firstPerson = true;
            rcGame.cameraController.yaw = 0.0f;
            rcGame.cameraController.pitch = -0.52f;
            rcGame.cameraController.syncTransformAndAim();
            rcGame.lighting.update(kSmokeDelta);
            rcGame.draw();
            rcGame.draw();
            TakeScreenshot("smoke-ejected-reactor.png");

            rcGame.player.position = Vector3{ejectedReactorPos.x, 0.0f, ejectedReactorPos.z};
            rcGame.player.rig.position = rcGame.player.position;
            rcGame.player.powerCharge.resetAll();
            rcGame.input.setMoveState(false, false, false, false);
            rcGame.input.setCrouchState(true);
            for (int f = 0; f < 200; ++f) {
                rcGame.player.update(kSmokeDelta, rcGame.input, 0.0f,
                                     Vector3Add(rcGame.player.position, Vector3{0.0f, 3.0f, 20.0f}));
                rcGame.updateReactorPowerCharges(kSmokeDelta);
                if (rcGame.player.powerCharge.tierFor(ReactorChargeType::Laser) >= 1) break;
            }
            rcGame.input.setCrouchState(false);
            torsoEjectedReactorOk =
                rcGame.player.powerCharge.tierFor(ReactorChargeType::Laser) == 1 &&
                rcGame.salvageSystem.wrecks()[wrecksBefore].reactorConsumed;
            rcGame.player.powerCharge.resetAll();
        }

        std::vector<size_t> headWreckIds;
        int colorSeen[3] = {0, 0, 0};
        for (size_t i = 0; i < victims.size(); ++i) {
            const float wx = -180.0f + static_cast<float>(i % 6) * 20.0f;
            const float wz = 240.0f + static_cast<float>(i / 6) * 22.0f;
            const Vector3 spot =
                rcGame.tacticalMap.snapToWalkable(Vector3{wx, 0.0f, wz})
                    .value_or(Vector3{wx, 0.0f, wz});
            victims[i]->position = Vector3{spot.x, 0.0f, spot.z};
            victims[i]->rig.position = victims[i]->position;
            victims[i]->yaw = 0.0f;
            victims[i]->rig.yaw = 0.0f;
            const size_t wIdx = rcGame.salvageSystem.wrecks().size();
            rcGame.damageSystem.applyDamage(*victims[i], 1.0e6f, victims[i]->position,
                                            RobotPart::Head);
            if (rcGame.salvageSystem.wrecks().size() > wIdx) {
                headWreckIds.push_back(wIdx);
                const ReactorChargeType rt = rcGame.salvageSystem.wrecks()[wIdx].reactorType;
                if (rt == ReactorChargeType::Laser) ++colorSeen[0];
                else if (rt == ReactorChargeType::Rocket) ++colorSeen[1];
                else if (rt == ReactorChargeType::Missile) ++colorSeen[2];
            }
        }
        // Let all head-killed bodies topple flat onto the ground so torsos crack open.
        for (int f = 0; f < 160; ++f) {
            rcGame.salvageSystem.update(kSmokeDelta, &rcGame.arena);
        }
        rcHeadKillReactorOk =
            torsoEjectedReactorOk && headWreckIds.size() >= 8 &&
            colorSeen[0] > 0 && colorSeen[1] > 0 && colorSeen[2] > 0;

        // Helper: find FallenBody piece world reactor position for a given wreck index.
        const auto reactorPosOf = [&](size_t wIdx) -> Vector3 {
            for (const auto& p : rcGame.salvageSystem.pieces()) {
                if (p.wreckIndex == wIdx && p.kind == SalvageSystem::PieceKind::FallenBody) {
                    return rcGame.salvageSystem.reactorWorldPos(p);
                }
            }
            return Vector3{};
        };

        // Deterministically assign first 7 head-kill wrecks:
        // [0],[1] = Green (Laser), [2],[3] = Orange (Rocket), [4],[5] = Red (Missile),
        // [6] = Green (Laser for AI crouch-charging).
        if (headWreckIds.size() >= 7) {
            rcGame.salvageSystem.setWreckReactorType(headWreckIds[0], ReactorChargeType::Laser, false);
            rcGame.salvageSystem.setWreckReactorType(headWreckIds[1], ReactorChargeType::Laser, false);
            rcGame.salvageSystem.setWreckReactorType(headWreckIds[2], ReactorChargeType::Rocket, false);
            rcGame.salvageSystem.setWreckReactorType(headWreckIds[3], ReactorChargeType::Rocket, false);
            rcGame.salvageSystem.setWreckReactorType(headWreckIds[4], ReactorChargeType::Missile, false);
            rcGame.salvageSystem.setWreckReactorType(headWreckIds[5], ReactorChargeType::Missile, false);
            rcGame.salvageSystem.setWreckReactorType(headWreckIds[6], ReactorChargeType::Laser, false);
        }

        // 2. Player crouches above Green (Laser) reactor #0 for 3.0s -> Lv1 (+30%, Orange glow),
        //    capturing mid-charge screenshot with cracked torso + bottom HUD "POWER CHARGE ACTIVE" bar!
        if (headWreckIds.size() >= 7) {
            // Keep AI charger away until step 4.
            if (aiCharger != nullptr) {
                aiCharger->position = Vector3{240.0f, 0.0f, 240.0f};
                aiCharger->rig.position = aiCharger->position;
            }
            const Vector3 r0 = reactorPosOf(headWreckIds[0]);
            rcGame.player.position = Vector3{r0.x, 0.0f, r0.z - 2.2f};
            rcGame.player.rig.position = rcGame.player.position;
            rcGame.player.yaw = 0.0f;
            rcGame.player.rig.yaw = 0.0f;
            rcGame.cameraController.firstPerson = true;
            rcGame.cameraController.yaw = 0.0f;
            rcGame.cameraController.pitch = -0.68f;  // look down at cracked torso reactor
            rcGame.cameraController.syncTransformAndAim();
            rcGame.input.setMoveState(false, false, false, false);
            rcGame.input.setCrouchState(true);

            // Hold crouch 1.5s -> bar halfway full, "POWER CHARGE ACTIVE" visible!
            for (int f = 0; f < 90; ++f) {
                rcGame.frame(kSmokeDelta);
            }
            const bool midChargingHudOk =
                rcGame.player.powerCharge.charging &&
                rcGame.player.powerCharge.chargingType == ReactorChargeType::Laser &&
                rcGame.hud.powerCharge().charging &&
                rcGame.hud.powerCharge().chargeFrac > 0.35f &&
                rcGame.hud.powerCharge().chargeFrac < 0.70f;
            rcGame.draw();
            rcGame.draw();
            TakeScreenshot("smoke-reactor-charge.png");

            // Continue crouching past 3.0s -> completes Lv1 Laser Power Charge (+30%, 60s)!
            for (int f = 0; f < 105; ++f) {
                rcGame.frame(kSmokeDelta);
            }
            rcGame.input.setCrouchState(false);

            const bool lv1Granted =
                rcGame.salvageSystem.wrecks()[headWreckIds[0]].reactorConsumed &&
                rcGame.player.powerCharge.tierFor(ReactorChargeType::Laser) == 1 &&
                rcGame.player.powerCharge.remainingFor(ReactorChargeType::Laser) > 55.0f &&
                std::fabs(rcGame.player.powerCharge.damageMultiplierFor(ReactorChargeType::Laser) - 1.30f) < 1e-3f;

            // Fire player dual pistols at an elevated test target -> exact +30% damage (2 * 6.5 = 13.0)
            // and bolt glow tier == 1 (Orange)!
            BuildingPiece dmgTarget;
            dmgTarget.type = PieceType::WallPanel;
            dmgTarget.center = Vector3{0.0f, 132.0f, 40.0f};
            dmgTarget.half = Vector3{12.0f, 12.0f, 1.0f};
            dmgTarget.health = dmgTarget.maxHealth = 200.0f;
            dmgTarget.baseColor = WHITE;
            rcGame.damageSystem.registerEntity(dmgTarget);

            rcGame.player.position = Vector3{0.0f, 130.0f, 0.0f};
            rcGame.player.rig.position = rcGame.player.position;
            rcGame.player.yaw = 0.0f;
            rcGame.player.rig.yaw = 0.0f;
            rcGame.player.rig.aimArms(0.0f, 1.0f);
            const Vector3 aimTarget{0.0f, 132.0f, 40.0f};
            rcGame.firePlayerVolley(&aimTarget);
            const float lv1Dealt = 200.0f - dmgTarget.health;
            const int lv1BoltTier = rcGame.laserSystem.lastBoltPowerTier();

            // Crouch over SECOND Green (Laser) reactor #1 for 3.0s -> Lv2 (+60%, Purple glow)!
            const Vector3 r1 = reactorPosOf(headWreckIds[1]);
            rcGame.player.position = Vector3{r1.x, 0.0f, r1.z - 1.6f};
            rcGame.player.rig.position = rcGame.player.position;
            rcGame.input.setCrouchState(true);
            for (int f = 0; f < 195; ++f) {
                rcGame.frame(kSmokeDelta);
            }
            rcGame.input.setCrouchState(false);
            const bool lv2Granted =
                rcGame.salvageSystem.wrecks()[headWreckIds[1]].reactorConsumed &&
                rcGame.player.powerCharge.tierFor(ReactorChargeType::Laser) == 2 &&
                std::fabs(rcGame.player.powerCharge.damageMultiplierFor(ReactorChargeType::Laser) - 1.60f) < 1e-3f;

            dmgTarget.health = 200.0f;
            rcGame.player.position = Vector3{0.0f, 130.0f, 0.0f};
            rcGame.player.rig.position = rcGame.player.position;
            rcGame.player.yaw = 0.0f;
            rcGame.player.rig.yaw = 0.0f;
            rcGame.player.rig.aimArms(0.0f, 1.0f);
            rcGame.firePlayerVolley(&aimTarget);
            const float lv2Dealt = 200.0f - dmgTarget.health;
            const int lv2BoltTier = rcGame.laserSystem.lastBoltPowerTier();

            rcPlayerLaserLv1Lv2Ok =
                midChargingHudOk && lv1Granted && lv2Granted &&
                std::fabs(lv1Dealt - 13.0f) < 0.05f && lv1BoltTier == 1 &&
                std::fabs(lv2Dealt - 16.0f) < 0.05f && lv2BoltTier == 2;

            // 3. Orange (Rocket) Lv1 -> Lv2 and Red (Missile) Lv1 -> Lv2 projectile glow + damage!
            const auto crouchChargeAt = [&](size_t wIdx) {
                const Vector3 rp = reactorPosOf(wIdx);
                rcGame.player.position = Vector3{rp.x, 0.0f, rp.z - 1.4f};
                rcGame.player.rig.position = rcGame.player.position;
                rcGame.input.setCrouchState(true);
                for (int f = 0; f < 195; ++f) rcGame.frame(kSmokeDelta);
                rcGame.input.setCrouchState(false);
            };
            crouchChargeAt(headWreckIds[2]);  // Orange Rocket Lv1
            const bool rktLv1 = rcGame.player.powerCharge.tierFor(ReactorChargeType::Rocket) == 1;
            const bool firedRkt1 = rcGame.rocketSystem.fire(
                Vector3{0.0f, 132.0f, 5.0f}, Vector3{0.0f, 0.0f, 1.0f}, &rcGame.player,
                false, rcGame.player.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket),
                rcGame.player.powerCharge.tierFor(ReactorChargeType::Rocket));
            const int rktTier1 =
                rcGame.rocketSystem.rocketCount() > 0
                    ? rcGame.rocketSystem.rocketState(rcGame.rocketSystem.rocketCount() - 1).powerChargeTier
                    : 0;
            // Tick cooldown & second Orange reactor -> Rocket Lv2 (Purple glow)!
            for (int f = 0; f < 200; ++f) rcGame.rocketSystem.update(kSmokeDelta);
            crouchChargeAt(headWreckIds[3]);  // Orange Rocket Lv2
            const bool rktLv2 = rcGame.player.powerCharge.tierFor(ReactorChargeType::Rocket) == 2;
            const bool firedRkt2 = rcGame.rocketSystem.fire(
                Vector3{0.0f, 132.0f, 5.0f}, Vector3{0.0f, 0.0f, 1.0f}, &rcGame.player,
                false, rcGame.player.powerCharge.damageMultiplierFor(ReactorChargeType::Rocket),
                rcGame.player.powerCharge.tierFor(ReactorChargeType::Rocket));
            const int rktTier2 =
                rcGame.rocketSystem.rocketCount() > 0
                    ? rcGame.rocketSystem.rocketState(rcGame.rocketSystem.rocketCount() - 1).powerChargeTier
                    : 0;

            crouchChargeAt(headWreckIds[4]);  // Red Missile Lv1
            const bool mslLv1 = rcGame.player.powerCharge.tierFor(ReactorChargeType::Missile) == 1;
            const Vector3 mOrig[3] = {
                {0.0f, 132.0f, 0.0f}, {0.3f, 132.0f, 0.0f}, {-0.3f, 132.0f, 0.0f}
            };
            const bool firedMsl1 = rcGame.rocketSystem.fireMissileSalvo(
                mOrig, Vector3{0.0f, 0.0f, 1.0f}, &rcGame.player, nullptr,
                Vector3{0.0f, 132.0f, 100.0f}, 2.0f, false,
                rcGame.player.powerCharge.damageMultiplierFor(ReactorChargeType::Missile),
                rcGame.player.powerCharge.tierFor(ReactorChargeType::Missile));
            const int mslTier1 =
                rcGame.rocketSystem.rocketCount() > 0
                    ? rcGame.rocketSystem.rocketState(rcGame.rocketSystem.rocketCount() - 1).powerChargeTier
                    : 0;
            crouchChargeAt(headWreckIds[5]);  // Red Missile Lv2
            const bool mslLv2 = rcGame.player.powerCharge.tierFor(ReactorChargeType::Missile) == 2;
            const bool firedMsl2 = rcGame.rocketSystem.fireMissileSalvo(
                mOrig, Vector3{0.0f, 0.0f, 1.0f}, &rcGame.player, nullptr,
                Vector3{0.0f, 132.0f, 100.0f}, 2.0f, false,
                rcGame.player.powerCharge.damageMultiplierFor(ReactorChargeType::Missile),
                rcGame.player.powerCharge.tierFor(ReactorChargeType::Missile));
            const int mslTier2 =
                rcGame.rocketSystem.rocketCount() > 0
                    ? rcGame.rocketSystem.rocketState(rcGame.rocketSystem.rocketCount() - 1).powerChargeTier
                    : 0;

            rcRocketMissileOk =
                rktLv1 && firedRkt1 && rktTier1 == 1 &&
                rktLv2 && firedRkt2 && rktTier2 == 2 &&
                mslLv1 && firedMsl1 && mslTier1 == 1 &&
                mslLv2 && firedMsl2 && mslTier2 == 2;

            // 4. AI robot walks to nearby glowing Green reactor #6, crouches for 3.0s,
            //    and receives Lv1 Laser Power Charge (+30%, Orange glow)!
            if (aiCharger != nullptr && rcGame.damageSystem.isAlive(*aiCharger)) {
                const Vector3 r6 = reactorPosOf(headWreckIds[6]);
                rcGame.player.position = Vector3{220.0f, 0.0f, 220.0f};
                rcGame.player.rig.position = rcGame.player.position;
                const Vector3 aiStart =
                    rcGame.tacticalMap.snapToWalkable(Vector3{r6.x, 0.0f, r6.z - 5.0f})
                        .value_or(Vector3{r6.x, 0.0f, r6.z - 4.0f});
                aiCharger->position = Vector3{aiStart.x, 0.0f, aiStart.z};
                aiCharger->rig.position = aiCharger->position;
                for (int f = 0; f < 360; ++f) {
                    rcGame.frame(kSmokeDelta);
                    if (aiCharger->powerCharge.tierFor(ReactorChargeType::Laser) >= 1) break;
                }
                rcAiCrouchChargeOk =
                    aiCharger->powerCharge.tierFor(ReactorChargeType::Laser) == 1 &&
                    std::fabs(aiCharger->powerCharge.damageMultiplierFor(ReactorChargeType::Laser) - 1.30f) < 1e-3f &&
                    rcGame.salvageSystem.wrecks()[headWreckIds[6]].reactorConsumed;
            }

            // 5. Save/Load persistence of active Power Charge buffs + 60s expiry!
            const std::string rcSaveDir = "saves_reactor_charge_smoke";
            const GameSaveData rcSnap = rcGame.captureSaveData();
            GameSaveData rcReloaded{};
            bool saveRestored = false;
            if (SaveSystem::saveToSlot(0, rcSnap, rcSaveDir) &&
                SaveSystem::loadFromSlot(0, rcReloaded, rcSaveDir)) {
                Game loadedRc(rcReloaded.config);
                loadedRc.smokeMode = true;
                loadedRc.applySaveData(rcReloaded);
                saveRestored =
                    loadedRc.player.powerCharge.tierFor(ReactorChargeType::Laser) == 2 &&
                    loadedRc.player.powerCharge.tierFor(ReactorChargeType::Rocket) == 2 &&
                    loadedRc.player.powerCharge.tierFor(ReactorChargeType::Missile) == 2 &&
                    loadedRc.player.powerCharge.remainingFor(ReactorChargeType::Missile) > 50.0f;
            }
            std::error_code ec;
            std::filesystem::remove_all(rcSaveDir, ec);

            PowerChargeState decayTest{};
            decayTest.grantCharge(ReactorChargeType::Laser);
            decayTest.update(59.0f);
            const bool stillActiveAt59 = decayTest.tierFor(ReactorChargeType::Laser) == 1;
            decayTest.update(1.5f);
            const bool expiredAfter60 = decayTest.tierFor(ReactorChargeType::Laser) == 0 &&
                                        std::fabs(decayTest.damageMultiplierFor(ReactorChargeType::Laser) - 1.0f) < 1e-3f;
            rcDurationSaveOk = saveRestored && stillActiveAt59 && expiredAfter60;
        }
    }
    passed = passed && rcHeadKillReactorOk && rcPlayerLaserLv1Lv2Ok &&
             rcRocketMissileOk && rcAiCrouchChargeOk && rcDurationSaveOk;
    TraceLog(LOG_INFO,
             "reactor-charge-smoke: headKillReactor=%d playerLaserLv1Lv2=%d rocketMissile=%d aiCrouchCharge=%d durationSave=%d",
             rcHeadKillReactorOk, rcPlayerLaserLv1Lv2Ok, rcRocketMissileOk,
             rcAiCrouchChargeOk, rcDurationSaveOk);

    // --- 10% Random Mech Part Looting & Equivalent Multi-Slot Inventory Weights
    //     (Arm = 4t/4 slots, Leg = 5t/5 slots, Reactor = 4t/4 slots, Small internals = 1t/1 slot) ---
    bool plWeightsSlotsOk = false;
    bool plDropRate10PctOk = false;
    bool plBodyLimbLootOk = false;
    bool plSaveLoadOk = false;
    {
        // 1. Exact weights & equivalent multi-slot occupation in Inventory.
        const ItemDef& armD = Inventory::itemDef(ItemId::PartArm);
        const ItemDef& legD = Inventory::itemDef(ItemId::PartLeg);
        const ItemDef& rctD = Inventory::itemDef(ItemId::PartReactor);
        const ItemDef& headD = Inventory::itemDef(ItemId::PartHead);
        const ItemDef& jetD = Inventory::itemDef(ItemId::PartJumpJets);
        const bool defsExact =
            std::fabs(armD.unitWeightTons - 4.0f) < 1e-3f && armD.slotCost == 4 &&
            std::fabs(legD.unitWeightTons - 5.0f) < 1e-3f && legD.slotCost == 5 &&
            std::fabs(rctD.unitWeightTons - 4.0f) < 1e-3f && rctD.slotCost == 4 &&
            std::fabs(headD.unitWeightTons - 1.0f) < 1e-3f && headD.slotCost == 1 &&
            std::fabs(jetD.unitWeightTons - 1.0f) < 1e-3f && jetD.slotCost == 1;

        Inventory testInv;
        const float aAdded = testInv.addItem(ItemId::PartArm, armD.unitWeightTons);
        const bool afterArm = std::fabs(aAdded - 4.0f) < 1e-3f &&
                              testInv.usedSlotCount() == 4 &&
                              std::fabs(testInv.totalWeightTons() - 4.0f) < 1e-3f;
        const float lAdded = testInv.addItem(ItemId::PartLeg, legD.unitWeightTons);
        const bool afterLeg = std::fabs(lAdded - 5.0f) < 1e-3f &&
                              testInv.usedSlotCount() == 9 &&
                              std::fabs(testInv.totalWeightTons() - 9.0f) < 1e-3f;
        const float hAdded = testInv.addItem(ItemId::PartHead, headD.unitWeightTons);
        const bool afterHead = std::fabs(hAdded - 1.0f) < 1e-3f &&
                               testInv.usedSlotCount() == 10 &&
                               std::fabs(testInv.totalWeightTons() - 10.0f) < 1e-3f &&
                               !testInv.canFitItem(ItemId::PartJumpJets);
        // Clearing ANY continuation slot of the 5-slot Leg must free all 5 slots & 5.0 tons!
        testInv.clearSlot(7);  // slot 7 is a continuation slot of the Leg in slots 4..8
        const bool freedAllFive = testInv.usedSlotCount() == 5 &&
                                  std::fabs(testInv.totalWeightTons() - 5.0f) < 1e-3f &&
                                  testInv.canFitItem(ItemId::PartReactor);
        const float rAdded = testInv.addItem(ItemId::PartReactor, rctD.unitWeightTons);
        const bool afterReactor = std::fabs(rAdded - 4.0f) < 1e-3f &&
                                  testInv.usedSlotCount() == 9 &&
                                  std::fabs(testInv.totalWeightTons() - 9.0f) < 1e-3f;
        plWeightsSlotsOk = defsExact && afterArm && afterLeg && afterHead &&
                           freedAllFive && afterReactor;

        // 2. Statistical 10% drop rate check over 250 destroyed robots.
        {
            DamageSystem statDs;
            SalvageSystem statSal;
            const bool defaultIs10Pct =
                std::fabs(statSal.partDropChance() - 0.10f) < 1e-4f;
            int drops = 0;
            bool sawLimb = false;
            bool sawReactorOrInternal = false;
            for (int i = 0; i < 250; ++i) {
                statSal.clear();  // avoid duplicate-owner skip on reused stack address
                AIRobot dummy(statDs, nullptr, RobotClass::Standard);
                dummy.position = Vector3{static_cast<float>(i), 0.0f, 0.0f};
                dummy.setDeathCause((i % 2 == 0) ? RobotDeathCause::HeadDestroyed
                                                 : RobotDeathCause::TorsoExploded);
                statSal.spawnFromRobot(dummy, nullptr, nullptr, nullptr);
                const ItemId p = statSal.wrecks()[0].lootPartId;
                if (p != ItemId::None) {
                    ++drops;
                    if (p == ItemId::PartArm || p == ItemId::PartLeg) sawLimb = true;
                    if (p == ItemId::PartReactor || p == ItemId::PartHead || p == ItemId::PartJumpJets) {
                        sawReactorOrInternal = true;
                    }
                }
                statDs.unregister(dummy);
            }
            // Binomial(250, 0.10): mean = 25, sigma ~ 4.74 -> [8, 52] is > 3.5 sigma wide.
            plDropRate10PctOk = defaultIs10Pct && drops >= 8 && drops <= 52 &&
                                sawLimb && sawReactorOrInternal;
        }

        // 3. Live body & limb part looting + multi-slot Inventory UI screenshot + Save/Load!
        Game plGame(MatchConfig::duel());
        plGame.smokeMode = true;
        plGame.player.maxShield = 1.0e5f;
        plGame.player.shield = 1.0e5f;
        plGame.salvageSystem.setPartDropChance(0.0f);  // assign exact test parts deterministically

        AIRobot* botHead = plGame.aiRobots[0].get();
        AIRobot* botTorso = plGame.aiRobots[1].get();
        // Use wide-open Duel road positions clear of buildings and pre-ruined scrap.
        botHead->position = Vector3{0.0f, 0.0f, -20.0f};
        botHead->rig.position = botHead->position;
        botHead->yaw = 0.0f;
        botTorso->position = Vector3{0.0f, 0.0f, -45.0f};
        botTorso->rig.position = botTorso->position;
        botTorso->yaw = 0.0f;

        const size_t wHeadIdx = plGame.salvageSystem.wrecks().size();
        plGame.damageSystem.applyDamage(*botHead, 1.0e6f, botHead->position, RobotPart::Head);
        plGame.salvageSystem.setWreckLootPart(wHeadIdx, ItemId::PartLeg, false);

        const size_t wTorsoIdx = plGame.salvageSystem.wrecks().size();
        plGame.damageSystem.applyDamage(*botTorso, 1.0e6f, botTorso->position, RobotPart::Torso);
        plGame.salvageSystem.setWreckLootPart(wTorsoIdx, ItemId::PartArm, false);

        for (int f = 0; f < 100; ++f) plGame.salvageSystem.update(kSmokeDelta, &plGame.arena);

        // Walk directly beside the fallen head-kill body and loot the 5t / 5-slot Leg with [E]!
        Vector3 headWorld = botHead->position;
        for (const auto& pc : plGame.salvageSystem.pieces()) {
            if (pc.wreckIndex == wHeadIdx && pc.kind == SalvageSystem::PieceKind::FallenBody) {
                headWorld = plGame.salvageSystem.pieceInteractPos(pc);
                break;
            }
        }
        plGame.player.position = Vector3{headWorld.x, 0.0f, headWorld.z - 2.2f};
        plGame.player.rig.position = plGame.player.position;
        plGame.player.yaw = 0.0f;
        plGame.cameraController.yaw = 0.0f;
        plGame.cameraController.pitch = -0.35f;
        plGame.cameraController.syncTransformAndAim();
        plGame.input.setInteractState(true);
        plGame.frame(kSmokeDelta);
        plGame.input.setInteractState(false);

        const bool lootedLeg =
            plGame.salvageSystem.wrecks()[wHeadIdx].lootPartCollected &&
            plGame.inventory.usedSlotCount() == 5 &&
            std::fabs(plGame.inventory.totalWeightTons() - 5.0f) < 1e-3f;

        // Walk directly beside the flung arm of the torso-kill wreck and loot the 4t / 4-slot Arm with [E]!
        Vector3 armWorld = botTorso->position;
        for (const auto& pc : plGame.salvageSystem.pieces()) {
            if (pc.wreckIndex == wTorsoIdx &&
                (pc.kind == SalvageSystem::PieceKind::ArmLeft ||
                 pc.kind == SalvageSystem::PieceKind::ArmRight)) {
                armWorld = plGame.salvageSystem.pieceInteractPos(pc);
                break;
            }
        }
        plGame.player.position = Vector3{armWorld.x, 0.0f, armWorld.z - 2.2f};
        plGame.player.rig.position = plGame.player.position;
        plGame.cameraController.yaw = 0.0f;
        plGame.cameraController.pitch = -0.35f;
        plGame.cameraController.syncTransformAndAim();
        plGame.input.setInteractState(true);
        plGame.frame(kSmokeDelta);
        plGame.input.setInteractState(false);

        const bool lootedArm =
            plGame.salvageSystem.wrecks()[wTorsoIdx].lootPartCollected &&
            plGame.inventory.usedSlotCount() == 9 &&
            std::fabs(plGame.inventory.totalWeightTons() - 9.0f) < 1e-3f;

        plBodyLimbLootOk = lootedLeg && lootedArm;

        // Capture screenshot of the 2D Cargo Inventory showing the 5-slot Leg (5.0t) + 4-slot Arm (4.0t)!
        plGame.inventory.setOpen(true);
        plGame.draw();
        plGame.draw();
        TakeScreenshot("smoke-part-loot-inventory.png");

        // 4. Save/Load persistence of multi-slot inventory links & wreck part-loot flags!
        // Reset wHeadIdx uncollected on a dummy save check so both collected & uncollected are verified.
        plGame.salvageSystem.setWreckLootPart(wHeadIdx, ItemId::PartReactor, false);
        const std::string plSaveDir = "saves_part_loot_smoke";
        const GameSaveData plSnap = plGame.captureSaveData();
        GameSaveData plReloaded{};
        if (SaveSystem::saveToSlot(0, plSnap, plSaveDir) &&
            SaveSystem::loadFromSlot(0, plReloaded, plSaveDir)) {
            Game loadedPl(plReloaded.config);
            loadedPl.smokeMode = true;
            loadedPl.applySaveData(plReloaded);
            const bool linksKept =
                loadedPl.inventory.usedSlotCount() == 9 &&
                std::fabs(loadedPl.inventory.totalWeightTons() - 9.0f) < 1e-3f &&
                loadedPl.inventory.resolveHeadSlot(2) == 0 &&
                loadedPl.inventory.resolveHeadSlot(7) == 5;
            const bool wreckPartKept =
                loadedPl.salvageSystem.wrecks().size() > wHeadIdx &&
                loadedPl.salvageSystem.wrecks()[wHeadIdx].lootPartId == ItemId::PartReactor &&
                !loadedPl.salvageSystem.wrecks()[wHeadIdx].lootPartCollected;
            plSaveLoadOk = linksKept && wreckPartKept;
        }
        std::error_code ec;
        std::filesystem::remove_all(plSaveDir, ec);
    }
    passed = passed && plWeightsSlotsOk && plDropRate10PctOk && plBodyLimbLootOk && plSaveLoadOk;
    TraceLog(LOG_INFO,
             "part-loot-slots-smoke: weightsSlots=%d dropRate10Pct=%d bodyLimbLoot=%d saveLoad=%d",
             plWeightsSlotsOk, plDropRate10PctOk, plBodyLimbLootOk, plSaveLoadOk);

    // --- West Basement Storage Vault Room + Side-Wall Racks + 8 x (10-slot / 10-ton) Containers ---
    bool bsRoomRacksOk = false;
    bool bsCapacity10x10Ok = false;
    bool bsTransferUiOk = false;
    bool bsSaveLoadOk = false;
    {
        Game bsGame(MatchConfig::survival());
        bsGame.smokeMode = true;
        const BasementSpec& b = bsGame.cityLayout.basement;

        // 1. Walk through the -X West Storage Room archway into the vault, verify
        //    8 containers (4 South rack + 4 North rack) and solid rack collision.
        bsGame.player.position = Vector3{-96.0f, b.floorY, b.storageDoorCenterZ};
        bsGame.player.rig.position = bsGame.player.position;
        bsGame.player.yaw = -PI * 0.5f;  // facing West (-X) into Storage Vault
        bsGame.player.rig.yaw = bsGame.player.yaw;
        bsGame.cameraController.yaw = bsGame.player.yaw;
        bsGame.cameraController.pitch = -0.05f;
        bsGame.input.setMoveState(true, false, false, false);
        for (int f = 0; f < 140; ++f) {
            bsGame.frame(kSmokeDelta);
        }
        bsGame.input.setMoveState(false, false, false, false);
        const bool walkedIntoVault =
            bsGame.arena.inBasementStorageRoom(bsGame.player.position.x, bsGame.player.position.z) &&
            bsGame.player.position.x < -112.0f;

        int southCnt = 0, northCnt = 0;
        for (int i = 0; i < bsGame.basementStorage.containerCount(); ++i) {
            if (bsGame.basementStorage.container(i).northWall) ++northCnt;
            else ++southCnt;
        }
        // Verify rack collision stops player approaching from the aisle from clipping into the North rack.
        Vector3 testProbe{-126.0f, b.floorY, b.storageRoomMaxZ - 7.5f};
        (void)bsGame.arena.collide(testProbe, kRobotRadius, bsGame.player.rig.build().topHeight);
        const bool rackBlocks = testProbe.z <= b.storageRoomMaxZ - 8.9f;

        bsRoomRacksOk =
            b.hasStorageSideRoom &&
            bsGame.basementStorage.enabled() &&
            bsGame.basementStorage.containerCount() == 8 &&
            southCnt == 4 && northCnt == 4 &&
            walkedIntoVault && rackBlocks;

        // Capture wide first-person view inside the West Storage Vault showing racks on BOTH walls!
        bsGame.player.position = Vector3{-104.0f, b.floorY, b.storageDoorCenterZ};
        bsGame.player.rig.position = bsGame.player.position;
        bsGame.player.yaw = -PI * 0.5f;
        bsGame.player.rig.yaw = bsGame.player.yaw;
        bsGame.cameraController.firstPerson = true;
        bsGame.cameraController.yaw = -PI * 0.5f;
        bsGame.cameraController.pitch = -0.06f;
        bsGame.cameraController.syncTransformAndAim();
        bsGame.hud.setPointerLocked(true);
        bsGame.lighting.update(kSmokeDelta);
        bsGame.refreshFixtureLights(bsGame.camera.position);
        bsGame.updateHeadlights();
        bsGame.updateHud();
        bsGame.draw();
        bsGame.draw();
        TakeScreenshot("smoke-basement-storage-room.png");

        // 2. Verify each container has 10 slots & 10.0-ton max capacity (including multi-slot parts),
        //    and containers are independent.
        bsGame.basementStorage.containerMutable(0).storage.clear(); bsGame.basementStorage.containerMutable(4).storage.clear(); bsGame.inventory.clear();
        bsGame.inventory.addItem(ItemId::PartLeg, Inventory::itemDef(ItemId::PartLeg).unitWeightTons);
        bsGame.inventory.addItem(ItemId::PartArm, Inventory::itemDef(ItemId::PartArm).unitWeightTons);
        bsGame.inventory.addItem(ItemId::PartJumpJets, Inventory::itemDef(ItemId::PartJumpJets).unitWeightTons);
        const bool pFull = bsGame.inventory.usedSlotCount() == 10 &&
                           std::fabs(bsGame.inventory.totalWeightTons() - 10.0f) < 1e-3f;

        // Move all 3 parts (5t + 4t + 1t = 10t / 10 slots) into Storage Container #01!
        const bool st1 = bsGame.basementStorage.transferFromPlayer(0, 0, bsGame.inventory);
        const bool st2 = bsGame.basementStorage.transferFromPlayer(0, 5, bsGame.inventory);
        const bool st3 = bsGame.basementStorage.transferFromPlayer(0, 9, bsGame.inventory);
        // Container #01 is now exact 10/10 slots & 10.0/10.0t -> must reject an extra item!
        bsGame.inventory.addItem(ItemId::PartHead, Inventory::itemDef(ItemId::PartHead).unitWeightTons);
        const bool rejectedFull = !bsGame.basementStorage.transferFromPlayer(0, 0, bsGame.inventory);
        // Container #05 (North Rack) is still empty -> accepts the 1t Head cleanly!
        const bool storedInOther = bsGame.basementStorage.transferFromPlayer(4, 0, bsGame.inventory);

        const Inventory& c0 = bsGame.basementStorage.container(0).storage;
        const Inventory& c4 = bsGame.basementStorage.container(4).storage;
        bsCapacity10x10Ok =
            pFull && st1 && st2 && st3 && rejectedFull && storedInOther &&
            c0.usedSlotCount() == 10 && std::fabs(c0.totalWeightTons() - 10.0f) < 1e-3f &&
            c4.usedSlotCount() == 1 && std::fabs(c4.totalWeightTons() - 1.0f) < 1e-3f &&
            bsGame.inventory.usedSlotCount() == 0;

        // 3. Stand in front of Container #01, press [E] to open transfer UI, take item back,
        //    and capture screenshot of the 10-slot Storage UI alongside Cargo Inventory!
        const Vector3 c0Interact = bsGame.basementStorage.container(0).interactPos;
        bsGame.player.position = c0Interact;
        bsGame.player.rig.position = c0Interact;
        bsGame.player.yaw = PI;  // facing South (-Z) directly at Container #01 on South rack
        bsGame.player.rig.yaw = PI;
        bsGame.cameraController.yaw = PI;
        bsGame.cameraController.pitch = -0.10f;
        bsGame.cameraController.syncTransformAndAim();
        bsGame.input.setInteractState(true);
        bsGame.frame(kSmokeDelta);
        bsGame.input.setInteractState(false);

        const bool openedByE = bsGame.basementStorage.isModalOpen() &&
                               bsGame.basementStorage.openContainerIndex() == 0 &&
                               bsGame.inventory.isOpen();
        // Pull the 4t / 4-slot Arm back into Player Cargo Inventory!
        const bool tookBack = bsGame.basementStorage.transferToPlayer(0, 5, bsGame.inventory);
        bsGame.draw();
        bsGame.draw();
        TakeScreenshot("smoke-basement-storage-ui.png");
        bsGame.basementStorage.closeModal();
        bsGame.inventory.setOpen(false);

        bsTransferUiOk =
            openedByE && tookBack &&
            bsGame.inventory.usedSlotCount() == 4 &&
            std::fabs(bsGame.inventory.totalWeightTons() - 4.0f) < 1e-3f &&
            c0.usedSlotCount() == 6 &&
            std::fabs(c0.totalWeightTons() - 6.0f) < 1e-3f;

        // 4. Save/Load persistence of all 8 basement storage containers & multi-slot links!
        const std::string bsSaveDir = "saves_basement_storage_smoke";
        const GameSaveData bsSnap = bsGame.captureSaveData();
        GameSaveData bsReloaded{};
        if (SaveSystem::saveToSlot(0, bsSnap, bsSaveDir) &&
            SaveSystem::loadFromSlot(0, bsReloaded, bsSaveDir)) {
            Game loadedBs(bsReloaded.config);
            loadedBs.smokeMode = true;
            loadedBs.applySaveData(bsReloaded);
            const Inventory& lc0 = loadedBs.basementStorage.container(0).storage;
            const Inventory& lc4 = loadedBs.basementStorage.container(4).storage;
            bsSaveLoadOk =
                lc0.usedSlotCount() == 6 &&
                std::fabs(lc0.totalWeightTons() - 6.0f) < 1e-3f &&
                lc0.resolveHeadSlot(3) == 0 &&
                lc4.usedSlotCount() == 1 &&
                std::fabs(lc4.totalWeightTons() - 1.0f) < 1e-3f;
        }
        std::error_code ec;
        std::filesystem::remove_all(bsSaveDir, ec);
    }
    passed = passed && bsRoomRacksOk && bsCapacity10x10Ok && bsTransferUiOk && bsSaveLoadOk;
    TraceLog(LOG_INFO,
             "basement-storage-smoke: roomRacks=%d capacity10x10=%d transferUi=%d saveLoad=%d",
             bsRoomRacksOk, bsCapacity10x10Ok, bsTransferUiOk, bsSaveLoadOk);

    // --- Dash Part Loadout Slot, SR1 (+30%) vs SR2/Med/Large, Titan No-Dash & Hold-to-Dash ---
    bool dpClassSpecsOk = false;
    bool dpHoldLengthOk = false;
    bool dpLoadoutSwapOk = false;
    bool dpTitanNoDashOk = false;
    bool dpSaveLoadOk = false;
    {
        const RobotBuild bSr2   = buildForClass(RobotClass::Standard);
        const RobotBuild bSr1   = buildForClass(RobotClass::ScoutSR1);
        const RobotBuild bMed   = buildForClass(RobotClass::Heavy);
        const RobotBuild bLarge = buildForClass(RobotClass::Large);
        const RobotBuild bTitan = buildForClass(RobotClass::Titan);
        dpClassSpecsOk =
            bSr2.dashPart.enabled &&
            std::fabs(bSr2.dashPart.speedUnitsPerSec - 30.0f) < 1e-3f &&
            std::fabs(bSr2.dashPart.maxDistanceUnits - 21.0f) < 1e-3f &&
            std::fabs(bSr2.dashPart.energyCost - 0.30f) < 1e-3f &&
            bSr1.dashPart.enabled &&
            std::fabs(bSr1.dashPart.speedUnitsPerSec - 39.0f) < 1e-3f &&
            std::fabs(bSr1.dashPart.maxDistanceUnits - 27.3f) < 1e-3f &&
            std::fabs(bSr1.dashPart.energyCost - 0.30f) < 1e-3f &&
            // Medium & Large share the exact SR2 dash part!
            bMed.dashPart.enabled &&
            std::fabs(bMed.dashPart.speedUnitsPerSec - bSr2.dashPart.speedUnitsPerSec) < 1e-3f &&
            std::fabs(bMed.dashPart.maxDistanceUnits - bSr2.dashPart.maxDistanceUnits) < 1e-3f &&
            bLarge.dashPart.enabled &&
            std::fabs(bLarge.dashPart.speedUnitsPerSec - bSr2.dashPart.speedUnitsPerSec) < 1e-3f &&
            std::fabs(bLarge.dashPart.maxDistanceUnits - bSr2.dashPart.maxDistanceUnits) < 1e-3f &&
            // Titan has no dash part and zero dash fuel!
            !bTitan.dashPart.enabled && bTitan.maxDashFuel == 0.0f;

        // 2. Variable hold-to-dash duration: releasing early stops immediately & spends proportional energy;
        //    holding past max distance stops automatically at max distance without re-igniting.
        DamageSystem holdDmg;
        PlayerRobot holdSr2{holdDmg, nullptr, nullptr, RobotClass::Standard};
        InputManager holdIn;
        const Vector3 holdAim{0.0f, 1.5f, 100.0f};
        holdIn.setMoveState(true, false, false, false);

        // Short hold: 14 frames (~1/3 of 42-frame full SR2 dash -> ~7.0u, ~0.10 energy)
        const float shortZ0 = holdSr2.position.z;
        const float shortF0 = holdSr2.dashFuel();
        holdIn.setDashState(true, true);
        holdSr2.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        holdIn.setDashState(false, true);
        for (int i = 0; i < 13; ++i) holdSr2.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        const bool dashingDuringShort = holdSr2.dashing();
        holdIn.setDashState(false, false);
        const float shortDist = holdSr2.position.z - shortZ0;
        const float shortEnergySpent = shortF0 - holdSr2.dashFuel();
        holdSr2.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        const bool stoppedOnRelease = !holdSr2.dashing();

        // Long hold (holding 70 frames > 42-frame max): caps at exact 21.0u & stops automatically!
        holdSr2.restoreMobilityFuel(holdSr2.jumpjetFuel(), holdSr2.maxDashFuel());
        const float longZ0 = holdSr2.position.z;
        holdIn.setDashState(true, true);
        holdSr2.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        holdIn.setDashState(false, true);
        for (int i = 0; i < 41; ++i) holdSr2.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        const float fullDistAtCap = holdSr2.position.z - longZ0;
        // Keep holding for 20 more frames: must stay stopped (!dashing) and NOT re-ignite!
        for (int i = 0; i < 20; ++i) holdSr2.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        const bool stoppedAtMaxWhileHeld = !holdSr2.dashing();
        holdIn.setDashState(false, false);

        dpHoldLengthOk =
            dashingDuringShort && stoppedOnRelease && stoppedAtMaxWhileHeld &&
            shortDist > 5.5f && shortDist < 8.5f &&
            shortEnergySpent > 0.07f && shortEnergySpent < 0.14f &&
            std::fabs(fullDistAtCap - 21.0f) < 0.75f;

        // 3. Loadout Dash Unit slot: Dash Unit is an internal part so changing it requires
        //    a Small Robot Factory; swap SR1 Vector Dash at the Basement Small Robot Factory
        //    -> +30% speed & distance (27.3u), and unequipping disables dashing cleanly;
        //    also screenshot [U] Loadout showing DASH UNIT slot!
        Game dpGame(MatchConfig::survival());
        dpGame.smokeMode = true;
        const bool startsSr2Dash = dpGame.mechLoadout.dashUnit() == ItemId::PartDashSR2 &&
                                   dpGame.player.canDash() &&
                                   std::fabs(dpGame.player.dashPart().maxDistanceUnits - 21.0f) < 1e-3f;
        dpGame.inventory.addItem(ItemId::PartDashSR1,
                                 Inventory::itemDef(ItemId::PartDashSR1).unitWeightTons);
        // Field equip must be blocked; Small Robot Factory terminal equip must succeed!
        const bool blockedInField =
            !dpGame.mechLoadout.equipBestSlotFromInventory(0, dpGame.inventory, dpGame.player);
        dpGame.mechLoadout.openFactoryTerminal("BASEMENT SMALL ROBOT FACTORY");
        const bool equippedSr1 =
            dpGame.mechLoadout.equipBestSlotFromInventory(0, dpGame.inventory, dpGame.player);
        dpGame.mechLoadout.closeFactoryTerminal();
        const bool hasSr1Now =
            blockedInField && equippedSr1 &&
            dpGame.mechLoadout.dashUnit() == ItemId::PartDashSR1 &&
            std::fabs(dpGame.player.dashPart().speedUnitsPerSec - 39.0f) < 1e-3f &&
            std::fabs(dpGame.player.dashPart().maxDistanceUnits - 27.3f) < 1e-3f &&
            dpGame.inventory.slots()[0].id == ItemId::PartDashSR2;

        // Screenshot [U] Loadout overlay with the new DASH UNIT slot + live hover tooltip!
        dpGame.mechLoadout.setOpen(true);
        dpGame.inventory.setOpen(true);
        dpGame.mechLoadout.setForcedHoverSlot(static_cast<int>(MechLoadout::Slot::DashDrive));
        dpGame.draw();
        dpGame.draw();
        TakeScreenshot("smoke-loadout-dash-slot.png");
        dpGame.mechLoadout.setForcedHoverSlot(-1);
        dpGame.mechLoadout.setOpen(false);
        dpGame.inventory.setOpen(false);

        // Verify SR2 player equipped with SR1 Vector Dash actually covers ~27.3u on full hold!
        PlayerRobot sr1Mod{holdDmg, nullptr, nullptr, RobotClass::Standard};
        sr1Mod.setDashPart(MechLoadout::dashPartSpecForItem(ItemId::PartDashSR1));
        const float modZ0 = sr1Mod.position.z;
        holdIn.setDashState(true, true);
        sr1Mod.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        holdIn.setDashState(false, true);
        for (int i = 0; i < 45; ++i) sr1Mod.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        holdIn.setDashState(false, false);
        const float modDist = sr1Mod.position.z - modZ0;

        // Unequip dash part -> player can no longer dash!
        PlayerRobot noDashP{holdDmg, nullptr, nullptr, RobotClass::Standard};
        noDashP.setDashPart(dashPartSpecNone());
        holdIn.setDashState(true, true);
        noDashP.update(kSmokeDelta, holdIn, 0.0f, holdAim);
        holdIn.setDashState(false, false);
        const bool unequippedBlocks = !noDashP.canDash() && !noDashP.dashing();
        dpLoadoutSwapOk = startsSr2Dash && hasSr1Now &&
                          std::fabs(modDist - 27.3f) < 0.85f && unequippedBlocks;

        // 4. Titan AI class cannot dash even when threatened at close range!
        Arena titanArena;
        std::vector<Building> titanNoBld;
        TacticalMap titanMap;
        titanMap.configure(&titanArena, &titanNoBld);
        titanMap.refreshIfNeeded(0, &holdDmg);
        AIRobot titanAi{holdDmg, nullptr, RobotClass::Titan};
        titanAi.setWorld(&titanArena, &titanMap);
        titanAi.position = Vector3{0.0f, 0.0f, 0.0f};
        titanAi.rig.position = titanAi.position;
        titanAi.teamId = 1;
        Damageable tDummy{};
        AiTargetSnapshot tSnap{};
        tSnap.entity = &tDummy;
        tSnap.position = Vector3{0.0f, 0.0f, 18.0f};
        tSnap.aimDirection = Vector3{0.0f, 0.0f, -1.0f};
        tSnap.health = tSnap.maxHealth = 100.0f;
        tSnap.shield = tSnap.maxShield = 100.0f;
        tSnap.teamId = 0;
        tSnap.isPlayer = true;
        std::vector<AiTargetSnapshot> tTargets{tSnap};
        bool titanEverDashed = false;
        for (int i = 0; i < 60; ++i) {
            titanAi.update(kSmokeDelta, tTargets);
            if (titanAi.dashing()) titanEverDashed = true;
        }
        dpTitanNoDashOk = !titanAi.canDash() && titanAi.dashFuel() == 0.0f && !titanEverDashed;

        // 5. Save/Load persistence of equipped Dash Unit (PartDashSR1 on SR2 chassis).
        const std::string dpSaveDir = "saves_dash_part_smoke";
        const GameSaveData dpSnap = dpGame.captureSaveData();
        GameSaveData dpReloaded{};
        if (SaveSystem::saveToSlot(0, dpSnap, dpSaveDir) &&
            SaveSystem::loadFromSlot(0, dpReloaded, dpSaveDir)) {
            Game dpLoaded(dpReloaded.config);
            dpLoaded.smokeMode = true;
            dpLoaded.applySaveData(dpReloaded);
            dpSaveLoadOk =
                dpLoaded.mechLoadout.dashUnit() == ItemId::PartDashSR1 &&
                std::fabs(dpLoaded.player.dashPart().speedUnitsPerSec - 39.0f) < 1e-3f &&
                std::fabs(dpLoaded.player.dashPart().maxDistanceUnits - 27.3f) < 1e-3f;
        }
        std::error_code ec;
        std::filesystem::remove_all(dpSaveDir, ec);
    }
    passed = passed && dpClassSpecsOk && dpHoldLengthOk && dpLoadoutSwapOk &&
             dpTitanNoDashOk && dpSaveLoadOk;
    TraceLog(LOG_INFO,
             "dash-part-hold-smoke: classSpecs=%d holdLength=%d loadoutSwap=%d titanNoDash=%d saveLoad=%d",
             dpClassSpecsOk, dpHoldLengthOk, dpLoadoutSwapOk, dpTitanNoDashOk, dpSaveLoadOk);

    // Distinct Robot Chassis (Main Brushed Armor vs Decorative Carbon-Weave Trim)
    // and Dedicated Weapon Alloy Texture verification + close-up studio capture.
    bool rwTexDistinctOk = false;
    bool rwNormalsDistinctOk = false;
    bool rwRigsBoundOk = false;
    {
        LightingSystem rwLs;
        rwLs.init();
        const Texture2D& robotTex = rwLs.robotMetalTexture();
        const Texture2D& robotNrm = rwLs.robotMetalNormalTexture();
        const Texture2D& weaponTex = rwLs.weaponMetalTexture();
        const Texture2D& weaponNrm = rwLs.weaponMetalNormalTexture();
        const Texture2D& concreteTex = rwLs.surfaceTextures().concreteTexture();
        const Texture2D& pillarTex = rwLs.surfaceTextures().pillarMetalTexture();

        rwTexDistinctOk =
            rwLs.surfaceTexturesReady() &&
            robotTex.id != 0 && robotTex.width == 1024 && robotTex.height == 512 &&
            weaponTex.id != 0 && weaponTex.width == 512 && weaponTex.height == 512 &&
            robotTex.id != weaponTex.id &&
            robotTex.id != concreteTex.id && robotTex.id != pillarTex.id &&
            weaponTex.id != concreteTex.id && weaponTex.id != pillarTex.id;
        rwNormalsDistinctOk =
            robotNrm.id != 0 && robotNrm.width == 1024 && robotNrm.height == 512 &&
            weaponNrm.id != 0 && weaponNrm.width == 512 && weaponNrm.height == 512 &&
            robotNrm.id != weaponNrm.id;

        RobotRig sr2Rig(standardBuild());
        sr2Rig.setShoulderRockets(true, false);
        sr2Rig.setShader(rwLs.getShader());
        sr2Rig.setMetalTexture(robotTex, &robotNrm);
        sr2Rig.setWeaponTexture(weaponTex, &weaponNrm);
        sr2Rig.setColors(0x283444u, 0xe89632u);
        sr2Rig.setVisorColor(kAllyVisorColor);
        sr2Rig.position = Vector3{-2.4f, 0.0f, 0.0f};
        sr2Rig.yaw = 0.36f;
        sr2Rig.pelvisYaw = 0.36f;
        sr2Rig.shoulderRocketLoaded = true;
        sr2Rig.aimArmsAt(Vector3{-0.8f, 3.6f, 12.0f}, 0.85f);

        RobotRig medRig(heavyBuild());
        medRig.setShader(rwLs.getShader());
        medRig.setMetalTexture(robotTex, &robotNrm);
        medRig.setWeaponTexture(weaponTex, &weaponNrm);
        medRig.setVisorColor(kEnemyVisorColor);
        medRig.position = Vector3{2.8f, 0.0f, -1.6f};
        medRig.yaw = -0.34f;
        medRig.pelvisYaw = -0.34f;
        medRig.shoulderRocketLoaded = true;
        medRig.aimArmsAt(Vector3{0.2f, 5.2f, 12.0f}, 0.85f);

        rwRigsBoundOk =
            sr2Rig.usesMetalTexture(robotTex) && sr2Rig.usesWeaponTexture(weaponTex) &&
            medRig.usesMetalTexture(robotTex) && medRig.usesWeaponTexture(weaponTex);

        // Bright close-up 3-point studio lighting so brushed armor, carbon-weave
        // decorative trim, and knurled/fluted weapon metal read unmistakably.
        rwLs.registerPointLight(Vector3{1.5f, 7.5f, 7.5f},
                                Vector3{0.96f, 0.98f, 1.00f}, 3.6f, 28.0f, false, 0, true);
        rwLs.registerPointLight(Vector3{-5.5f, 5.2f, 5.5f},
                                Vector3{0.62f, 0.84f, 1.00f}, 2.4f, 24.0f, false, 0, true);
        rwLs.registerPointLight(Vector3{5.5f, 4.5f, 4.2f},
                                Vector3{1.00f, 0.78f, 0.56f}, 2.2f, 24.0f, false, 0, true);

        Camera3D rwCam{};
        rwCam.position = Vector3{0.2f, 4.8f, 10.6f};
        rwCam.target = Vector3{0.2f, 4.3f, -0.4f};
        rwCam.up = Vector3{0.0f, 1.0f, 0.0f};
        rwCam.fovy = 42.0f;
        rwCam.projection = CAMERA_PERSPECTIVE;
        const float rwAspect =
            static_cast<float>(GetScreenWidth()) /
            std::max(1.0f, static_cast<float>(GetScreenHeight()));
        const geom::Frustum rwFrust = geom::Frustum::fromCamera(rwCam, rwAspect);

        for (int f = 0; f < 3; ++f) {
            rwLs.update(kSmokeDelta);
            BeginDrawing();
            ClearBackground(Color{14, 18, 26, 255});
            BeginMode3D(rwCam);
            rwLs.beginLighting(rwCam, &rwFrust, GetScreenWidth(), GetScreenHeight());
            rwLs.endWorldPass();
            rwLs.bindRobotMetalMaterial(kRobotSurfaceMetallic, kRobotSurfaceRoughness,
                                        1.0f, 0.62f);
            sr2Rig.draw();
            medRig.draw();
            rwLs.clearNormalMap();
            EndMode3D();
            DrawText("ROBOT ARMOR (BRUSHED TITANIUM) | DECORATIVE TRIM (CARBON-WEAVE) | WEAPONS (KNURLED/FLUTED)",
                     18, 16, 18, Color{220, 236, 255, 255});
            EndDrawing();
        }
        TakeScreenshot("smoke-robot-weapon-textures.png");
    }
    passed = passed && rwTexDistinctOk && rwNormalsDistinctOk && rwRigsBoundOk;
    TraceLog(LOG_INFO,
             "robot-weapon-textures-smoke: distinct=%d normals=%d rigsBound=%d",
             rwTexDistinctOk, rwNormalsDistinctOk, rwRigsBoundOk);

    // Player Small Robot Factory Parts Refit verification:
    //   - Legs, arms, torso, head, and internal parts (reactor, jump jets, dash unit)
    //     cannot be changed in field [U] loadout or [I] inventory; weapons still can.
    //   - Going to a Small Robot Factory (Basement / North Military Base) & pressing [E]
    //     opens the CRT Refit Terminal where all parts can be swapped/removed just like
    //     the Ally Small Robot Factory, with core-part checks, optional-part warning,
    //     live PlayerRobot stat updates, and Save/Load persistence.
    bool pfFieldLockedOk = false;
    bool pfPromptOk = false;
    bool pfFactorySwapOk = false;
    bool pfCoreWarnLiveOk = false;
    bool pfSaveLoadOk = false;
    {
        Game pfGame(MatchConfig::survival());
        pfGame.smokeMode = true;

        // 1. Outside a Small Robot Factory, chassis & internal parts are locked while
        //    weapons still swap freely in field [U] Loadout / [I] Inventory.
        pfGame.player.position = Vector3{0.0f, 0.0f, -60.0f};
        pfGame.player.rig.position = pfGame.player.position;
        const bool noPromptInStreet = !pfGame.queryPlayerSmallFactoryPrompt().visible;

        pfGame.inventory.clear();
        pfGame.inventory.addItem(ItemId::PartLeg, Inventory::itemDef(ItemId::PartLeg).unitWeightTons);
        pfGame.inventory.addItem(ItemId::PartDashSR1, Inventory::itemDef(ItemId::PartDashSR1).unitWeightTons);
        pfGame.inventory.addItem(ItemId::LaserRifle, Inventory::itemDef(ItemId::LaserRifle).unitWeightTons);
        const int legSlot = 0;
        const int dashSlot = 5;
        const int rifleSlot = 6;

        std::string lockMsg;
        const bool legFieldBlocked =
            !pfGame.mechLoadout.equipFromInventorySlot(
                legSlot, MechLoadout::Slot::LeftLeg, pfGame.inventory, &lockMsg, false, &pfGame.player) &&
            lockMsg.find("SMALL ROBOT FACTORY") != std::string::npos;
        const bool dashFieldBlocked =
            !pfGame.mechLoadout.equipBestSlotFromInventory(
                dashSlot, pfGame.inventory, pfGame.player, &lockMsg, false);
        const bool unequipArmFieldBlocked =
            !pfGame.mechLoadout.unequipToInventory(
                MechLoadout::Slot::LeftArm, pfGame.inventory, &lockMsg, false, &pfGame.player);
        const bool unequipTorsoFieldBlocked =
            !pfGame.mechLoadout.unequipToInventory(
                MechLoadout::Slot::Torso, pfGame.inventory, &lockMsg, false, &pfGame.player);
        const bool unequipJetsFieldBlocked =
            !pfGame.mechLoadout.unequipToInventory(
                MechLoadout::Slot::JumpJets, pfGame.inventory, &lockMsg, false, &pfGame.player);
        // Weapons remain freely swappable in the field!
        const bool weaponFieldOk =
            pfGame.mechLoadout.equipBestSlotFromInventory(
                rifleSlot, pfGame.inventory, pfGame.player, &lockMsg, false) &&
            pfGame.mechLoadout.hasTwoHandedRifle();
        pfFieldLockedOk = legFieldBlocked && dashFieldBlocked && unequipArmFieldBlocked &&
                          unequipTorsoFieldBlocked && unequipJetsFieldBlocked && weaponFieldOk;

        // 2. [E] Small Robot Factory prompt appears at BOTH Basement & North Base Small Factories.
        pfGame.player.position = pfGame.cityLayout.basement.factorySpawnPos;
        pfGame.player.rig.position = pfGame.player.position;
        const auto basePrompt = pfGame.queryPlayerSmallFactoryPrompt();

        pfGame.player.position = pfGame.militaryBase.smallFactoryPad();
        pfGame.player.rig.position = pfGame.player.position;
        const auto northPrompt = pfGame.queryPlayerSmallFactoryPrompt();
        pfPromptOk = noPromptInStreet && basePrompt.visible && northPrompt.visible;

        // 3. Open Small Robot Factory Terminal: swap destroyed LeftArm with fresh PartArm,
        //    swap SR2 Dash -> SR1 Dash, and swap Torso in-place (5-slot atomic swap!).
        pfGame.player.position = pfGame.cityLayout.basement.factorySpawnPos;
        pfGame.player.rig.position = pfGame.player.position;
        pfGame.inventory.clear();
        pfGame.inventory.addItem(ItemId::PartArm, Inventory::itemDef(ItemId::PartArm).unitWeightTons);
        pfGame.inventory.addItem(ItemId::PartTorso, Inventory::itemDef(ItemId::PartTorso).unitWeightTons);
        pfGame.inventory.addItem(ItemId::PartDashSR1, Inventory::itemDef(ItemId::PartDashSR1).unitWeightTons);

        // Destroy player's LeftArm in combat first; replacing it at factory must restore full HP!
        pfGame.player.parts[static_cast<int>(RobotPart::ArmL)].health = 0.0f;
        pfGame.player.parts[static_cast<int>(RobotPart::ArmL)].destroyed = true;
        pfGame.player.rig.armDestroyed[0] = true;

        pfGame.mechLoadout.openFactoryTerminal(basePrompt.factoryName);
        pfGame.inventory.setOpen(true);

        // Capture screenshot of the CRT Small Robot Factory Refit Terminal + Inventory!
        pfGame.draw();
        pfGame.draw();
        TakeScreenshot("smoke-player-factory-terminal.png");

        const bool armReplaced =
            pfGame.mechLoadout.equipFromInventorySlot(
                0, MechLoadout::Slot::LeftArm, pfGame.inventory, nullptr, false, &pfGame.player);
        pfGame.mechLoadout.syncToRobot(pfGame.player);
        const bool armRestored =
            armReplaced && !pfGame.player.parts[static_cast<int>(RobotPart::ArmL)].destroyed &&
            !pfGame.player.rig.armDestroyed[0] &&
            pfGame.player.parts[static_cast<int>(RobotPart::ArmL)].health >=
                pfGame.player.parts[static_cast<int>(RobotPart::ArmL)].max - 1e-2f;

        // Torso sits at slot 4 (5 slots / 5 tons) — atomic swap exchanges old torso back to inventory!
        const bool torsoSwapped =
            pfGame.mechLoadout.equipFromInventorySlot(
                4, MechLoadout::Slot::Torso, pfGame.inventory, nullptr, false, &pfGame.player);
        // SR1 Dash sits at slot 9 (1 slot / 1 ton)
        const bool dashSwapped =
            pfGame.mechLoadout.equipFromInventorySlot(
                9, MechLoadout::Slot::DashDrive, pfGame.inventory, nullptr, false, &pfGame.player);
        pfGame.mechLoadout.syncToRobot(pfGame.player);
        pfFactorySwapOk = armRestored && torsoSwapped && dashSwapped &&
                          pfGame.mechLoadout.dashUnit() == ItemId::PartDashSR1;

        // 4. Core-part exit block + optional-part warning + live PlayerRobot effect!
        pfGame.inventory.clear();
        const bool removedReactor =
            pfGame.mechLoadout.unequipToInventory(
                MechLoadout::Slot::Reactor, pfGame.inventory, nullptr, false, &pfGame.player);
        std::string closeMsg;
        const bool blockedNoCore =
            !pfGame.mechLoadout.requestCloseFactoryTerminal(&closeMsg) &&
            !pfGame.mechLoadout.hasRequiredCoreParts() &&
            pfGame.mechLoadout.isFactoryTerminalOpen();
        const bool reinstalledReactor =
            pfGame.mechLoadout.equipFromInventorySlot(
                0, MechLoadout::Slot::Reactor, pfGame.inventory, nullptr, false, &pfGame.player);

        // Remove optional LeftLeg (5t) and JumpJets (1t) -> triggers warning modal!
        const bool removedLeg =
            pfGame.mechLoadout.unequipToInventory(
                MechLoadout::Slot::LeftLeg, pfGame.inventory, nullptr, false, &pfGame.player);
        const bool removedJets =
            pfGame.mechLoadout.unequipToInventory(
                MechLoadout::Slot::JumpJets, pfGame.inventory, nullptr, false, &pfGame.player);
        pfGame.mechLoadout.syncToRobot(pfGame.player);
        pfGame.syncSkillsToSystems(/*preserveCurrentHp=*/false);

        const bool warningShown =
            !pfGame.mechLoadout.requestCloseFactoryTerminal(&closeMsg) &&
            pfGame.mechLoadout.isFactoryWarningOpen();
        const bool confirmedExit =
            pfGame.mechLoadout.confirmCloseFactoryTerminal() &&
            !pfGame.mechLoadout.isFactoryTerminalOpen();
        pfGame.inventory.setOpen(false);

        pfCoreWarnLiveOk =
            removedReactor && blockedNoCore && reinstalledReactor &&
            removedLeg && removedJets && warningShown && confirmedExit &&
            !pfGame.player.jumpJetsInstalled() &&
            pfGame.player.maxJumpjetFuel() == 0.0f &&
            pfGame.player.parts[static_cast<int>(RobotPart::LegL)].destroyed &&
            pfGame.player.rig.partHidden[static_cast<int>(RobotPart::LegL)] &&
            std::fabs(pfGame.player.speedScale() - 0.5f) < 1e-3f;

        // 5. Save/Load persistence of custom installed/removed player parts!
        const std::string pfSaveDir = "saves_player_factory_smoke";
        const GameSaveData pfSnap = pfGame.captureSaveData();
        GameSaveData pfReloaded{};
        if (SaveSystem::saveToSlot(0, pfSnap, pfSaveDir) &&
            SaveSystem::loadFromSlot(0, pfReloaded, pfSaveDir)) {
            Game pfLoaded(pfReloaded.config);
            pfLoaded.smokeMode = true;
            pfLoaded.applySaveData(pfReloaded);
            pfSaveLoadOk =
                pfLoaded.mechLoadout.partInSlot(MechLoadout::Slot::LeftLeg) == ItemId::None &&
                pfLoaded.mechLoadout.partInSlot(MechLoadout::Slot::JumpJets) == ItemId::None &&
                pfLoaded.mechLoadout.dashUnit() == ItemId::PartDashSR1 &&
                !pfLoaded.player.jumpJetsInstalled() &&
                pfLoaded.player.rig.partHidden[static_cast<int>(RobotPart::LegL)];
        }
        std::error_code ec;
        std::filesystem::remove_all(pfSaveDir, ec);
    }
    passed = passed && pfFieldLockedOk && pfPromptOk && pfFactorySwapOk &&
             pfCoreWarnLiveOk && pfSaveLoadOk;
    TraceLog(LOG_INFO,
             "player-factory-parts-smoke: fieldLocked=%d prompt=%d factorySwap=%d coreWarnLive=%d saveLoad=%d",
             pfFieldLockedOk, pfPromptOk, pfFactorySwapOk, pfCoreWarnLiveOk, pfSaveLoadOk);

    // New Basement Rooms verification:
    //   1. Command & Monitor Console Room (sloped recessed walls, wall monitors,
    //      bottom control panels, and interactable [E] empty Journal menu)
    //   2. Allied Medium Robot Construction Room (spacious chamber with an empty
    //      Medium Robot Construction Building robots can walk right into)
    bool bmBoundsOk = false;
    bool bmJournalUiOk = false;
    bool bmMediumBayOk = false;
    bool bmRayHitOk = false;
    {
        Game bmGame(MatchConfig::survival());
        bmGame.smokeMode = true;
        const BasementSpec& b = bmGame.cityLayout.basement;

        // 1. Non-overlapping bounds for both new rooms & archway clearance.
        bmBoundsOk =
            b.enabled && b.hasCommandSideRoom && b.hasMediumFactorySideRoom &&
            b.commandRoomMinX == b.halfX && b.commandRoomMaxX > b.commandRoomMinX + 50.0f &&
            b.commandRoomMaxZ < b.allyRoomMinZ &&
            b.mediumRoomMinX == b.halfX && b.mediumRoomMaxX > b.mediumRoomMinX + 60.0f &&
            b.mediumRoomMaxZ < b.commandRoomMinZ &&
            bmGame.arena.inBasementCommandRoom(134.0f, b.commandDoorCenterZ) &&
            bmGame.arena.inBasementMediumFactoryRoom(b.mediumFactoryPos.x, b.mediumFactoryPos.z);

        // 2. Walk into the Command Room, stand near the bottom console, verify [E]
        //    prompt & empty Journal menu, and capture interior + Journal UI screenshots!
        bmGame.player.position = Vector3{108.0f, b.floorY, b.commandDoorCenterZ};
        bmGame.player.yaw = PI * 0.5f;  // looking +X directly across the Command Room
        bmGame.player.rig.position = bmGame.player.position;
        bmGame.player.rig.yaw = bmGame.player.yaw;
        bmGame.cameraController.firstPerson = true;
        bmGame.cameraController.yaw = PI * 0.5f;
        bmGame.cameraController.pitch = 0.04f;
        bmGame.cameraController.syncTransformAndAim();
        bmGame.frame(kSmokeDelta);
        bmGame.draw();
        bmGame.draw();
        TakeScreenshot("smoke-basement-command-room.png");

        // Walk forward up to the East sloped console desk & press [E]
        bmGame.player.position = Vector3{148.0f, b.floorY, b.commandDoorCenterZ};
        bmGame.player.rig.position = bmGame.player.position;
        (void)bmGame.arena.collide(bmGame.player.position, bmGame.player.rig.build().radius,
                                   bmGame.player.rig.build().topHeight);
        const auto jPrompt = bmGame.basementJournal.queryPrompt(bmGame.player.position);
        bmGame.basementJournal.openJournal();
        const bool openedEmpty =
            bmGame.basementJournal.isModalOpen() &&
            bmGame.basementJournal.entryCount() == 0;
        bmGame.draw();
        bmGame.draw();
        TakeScreenshot("smoke-basement-journal-ui.png");
        bmGame.basementJournal.closeJournal();
        bmJournalUiOk =
            jPrompt.visible && openedEmpty && !bmGame.basementJournal.isModalOpen();

        // 3. Walk into the empty Allied Medium Robot Construction Building (confirm
        //    both small & 10.55u-tall Medium robot fit cleanly onto the empty pad!).
        Vector3 medProbe = b.mediumFactoryPos;  // (146, -24, -92)
        const RobotBuild medBuild = heavyBuild();
        (void)bmGame.arena.collide(medProbe, medBuild.radius, medBuild.topHeight);
        const bool medPadOpen =
            Vector3Distance(medProbe, b.mediumFactoryPos) < 0.25f;

        // Place camera just inside the 28u entrance archway looking +X into the
        // empty Allied Medium Robot Construction Building!
        bmGame.player.position = Vector3{106.0f, b.floorY, b.mediumDoorCenterZ};
        bmGame.player.yaw = PI * 0.5f;
        bmGame.player.rig.position = bmGame.player.position;
        bmGame.player.rig.yaw = bmGame.player.yaw;
        bmGame.cameraController.yaw = PI * 0.5f;
        bmGame.cameraController.pitch = 0.08f;
        bmGame.cameraController.syncTransformAndAim();
        bmGame.frame(kSmokeDelta);
        bmGame.draw();
        bmGame.draw();
        TakeScreenshot("smoke-basement-medium-factory.png");
        bmMediumBayOk = medPadOpen &&
                        bmGame.arena.inBasementMediumFactoryRoom(medProbe.x, medProbe.z);

        // 4. Verify raycasts hit Command Room console/wall and Medium Construction Building rear wall.
        float cmdT = 0.0f;
        const bool hitCmdWall = bmGame.arena.rayHitBasement(
            Ray{Vector3{130.0f, b.floorY + 2.0f, b.commandDoorCenterZ}, Vector3{1.0f, 0.0f, 0.0f}},
            60.0f, cmdT);
        float medT = 0.0f;
        const bool hitMedCore = bmGame.arena.rayHitBasement(
            Ray{Vector3{130.0f, b.floorY + 6.0f, b.mediumDoorCenterZ}, Vector3{1.0f, 0.0f, 0.0f}},
            60.0f, medT);
        bmRayHitOk = hitCmdWall && cmdT > 15.0f && cmdT < 40.0f &&
                     hitMedCore && medT > 25.0f && medT < 45.0f;

        // 5. Capture visual verification screenshots of the South basement walls
        //    aligned flush with the basement blast doors (interior & ramp approach views).
        bmGame.player.position = Vector3{0.0f, b.floorY, b.rampBottomZ + 44.0f};
        bmGame.player.yaw = PI;  // looking South (-Z) directly at the blast doors & aligned South walls
        bmGame.player.rig.position = bmGame.player.position;
        bmGame.player.rig.yaw = bmGame.player.yaw;
        bmGame.cameraController.yaw = PI;
        bmGame.cameraController.pitch = 0.02f;
        bmGame.cameraController.syncTransformAndAim();
        bmGame.frame(kSmokeDelta);
        bmGame.draw();
        bmGame.draw();
        TakeScreenshot("smoke-basement-ramp-doors-in.png");

        const float midRampZ = (b.rampTopZ + b.rampBottomZ) * 0.5f;
        bmGame.player.position = Vector3{0.0f, bmGame.arena.basementRampY(midRampZ), midRampZ};
        bmGame.player.yaw = 0.0f;  // looking North (+Z) down the ramp straight at the blast doors
        bmGame.player.rig.position = bmGame.player.position;
        bmGame.player.rig.yaw = bmGame.player.yaw;
        bmGame.cameraController.yaw = 0.0f;
        bmGame.cameraController.pitch = -0.22f;
        bmGame.cameraController.syncTransformAndAim();
        bmGame.frame(kSmokeDelta);
        bmGame.draw();
        bmGame.draw();
        TakeScreenshot("smoke-basement-ramp-doors-out.png");
    }
    passed = passed && bmBoundsOk && bmJournalUiOk && bmMediumBayOk && bmRayHitOk;
    TraceLog(LOG_INFO,
             "basement-command-medium-smoke: bounds=%d journalUi=%d mediumBay=%d rayHit=%d",
             bmBoundsOk, bmJournalUiOk, bmMediumBayOk, bmRayHitOk);

    // East 600u Cratered Wasteland, Extended Railway, Dark Ruins & Robot Relocation smoke test.
    bool ewBoundsCratersOk = false;
    bool ewTraverseOk = false;
    bool ewRailwayPiersOk = false;
    bool ewDarkRuinsDebrisOk = false;
    bool ewSpawnsOk = false;
    {
        Game ewGame(MatchConfig::survival());
        ewGame.smokeMode = true;
        const CityLayout& cl = ewGame.cityLayout;
        const float eastEdge = -cl.arenaSize * 0.5f;  // -600
        const float titanH = titanBuild().topHeight;  // ~22.2u

        int smallC = 0, medC = 0, largeC = 0;
        const CraterSpec* sampleLarge = nullptr;
        for (const CraterSpec& c : cl.craters) {
            if (c.depth >= titanH - 0.5f) {
                ++largeC;
                if (sampleLarge == nullptr) sampleLarge = &c;
            } else if (c.depth >= 8.5f) {
                ++medC;
            } else if (c.depth >= 3.0f) {
                ++smallC;
            }
        }
        const float largeBottomY =
            sampleLarge != nullptr ? ewGame.arena.terrainGroundHeight(sampleLarge->position) : 0.0f;
        ewBoundsCratersOk =
            cl.eastExtension >= 599.0f && ewGame.arena.minX() <= -1199.0f &&
            smallC >= 12 && medC >= 8 && largeC >= 5 &&
            largeBottomY <= -(titanH - 0.6f);

        // Traverse a player robot smoothly across a Titan-deep Large Crater rim -> floor -> rim!
        if (sampleLarge != nullptr) {
            const float cx = sampleLarge->position.x;
            const float cz = sampleLarge->position.z;
            const float r = sampleLarge->radius;
            ewGame.player.position = Vector3{cx - r * 1.15f, ewGame.arena.terrainGroundHeight(Vector3{cx - r * 1.15f, 0.0f, cz}), cz};
            ewGame.player.rig.position = ewGame.player.position;
            float lowestSeen = 0.0f;
            float highestRimSeen = -100.0f;
            bool teleportedToBasement = false;
            constexpr int kSteps = 90;
            for (int s = 0; s <= kSteps; ++s) {
                const float x = (cx - r * 1.15f) + (2.30f * r) * (static_cast<float>(s) / static_cast<float>(kSteps));
                ewGame.player.position.x = x;
                ewGame.player.position.z = cz;
                (void)ewGame.arena.collide(ewGame.player.position, ewGame.player.rig.build().radius,
                                           ewGame.player.rig.build().topHeight);
                if (ewGame.player.position.x > eastEdge + 20.0f) teleportedToBasement = true;
                const float ty = ewGame.arena.terrainGroundHeight(ewGame.player.position);
                ewGame.player.position.y = ty;
                lowestSeen = std::min(lowestSeen, ty);
                highestRimSeen = std::max(highestRimSeen, ty);
            }
            float rayT = 0.0f;
            const bool rayHitsCrater = ewGame.arena.rayHitTerrain(
                Ray{Vector3{cx, 10.0f, cz}, Vector3{0.0f, -1.0f, 0.0f}}, 60.0f, rayT);
            ewTraverseOk = !teleportedToBasement && lowestSeen <= -(titanH - 0.8f) &&
                           highestRimSeen > 0.5f && rayHitsCrater && rayT > 28.0f && rayT < 36.0f;
        }

        // Verify railway extends to outer east edge, ZERO craters sit under any pier,
        // and BOTH sides of the extended railway have roads & half-destroyed dark buildings.
        bool allPiersSolid = cl.railway.enabled && cl.railway.xMin <= -1195.0f &&
                             !cl.railway.pierXs.empty();
        int eastPiers = 0;
        for (float px : cl.railway.pierXs) {
            if (px < eastEdge) ++eastPiers;
            const float h0 = ewGame.arena.terrainGroundHeight(Vector3{px, 0.0f, cl.railway.z});
            const float hN = ewGame.arena.terrainGroundHeight(Vector3{px, 0.0f, cl.railway.z + 4.3f});
            const float hS = ewGame.arena.terrainGroundHeight(Vector3{px, 0.0f, cl.railway.z - 4.3f});
            if (h0 < -0.25f || hN < -0.25f || hS < -0.25f) allPiersSolid = false;
        }
        int railRoadsNorth = 0, railRoadsSouth = 0;
        for (const CityRoad& rd : cl.roads) {
            if (rd.center.x < eastEdge) {
                if (rd.center.z > cl.railway.z + 8.0f && rd.center.z < cl.railway.z + 36.0f) ++railRoadsNorth;
                if (rd.center.z < cl.railway.z - 8.0f && rd.center.z > cl.railway.z - 36.0f) ++railRoadsSouth;
            }
        }
        int railBldNorth = 0, railBldSouth = 0;
        int eastBuildings = 0;
        int eastBuildingsWithLights = 0;
        for (const Building& b : ewGame.buildings) {
            if (b.origin.x < eastEdge) {
                ++eastBuildings;
                if (!b.lightFixtures.empty() || !b.noLights) ++eastBuildingsWithLights;
                if (b.origin.z > cl.railway.z + 26.0f && b.origin.z < cl.railway.z + 65.0f) ++railBldNorth;
                if (b.origin.z < cl.railway.z - 26.0f && b.origin.z > cl.railway.z - 65.0f) ++railBldSouth;
            }
        }
        ewRailwayPiersOk = allPiersSolid && eastPiers >= 8 &&
                           railRoadsNorth >= 1 && railRoadsSouth >= 1 &&
                           railBldNorth >= 4 && railBldSouth >= 4;

        int eastDebrisProps = 0;
        for (const auto& grp : cl.props) {
            for (const PropSpec& p : grp) {
                if (p.position.x < eastEdge) ++eastDebrisProps;
            }
        }
        ewDarkRuinsDebrisOk = eastBuildings >= 25 && eastBuildingsWithLights == 0 &&
                              eastDebrisProps >= 120;

        // Verify Titan is in the middle of East Wasteland and 2 Large robots flank North Base.
        AIRobot* titanBot = nullptr;
        AIRobot* largeEast = nullptr;
        AIRobot* largeWest = nullptr;
        const MilitaryBaseSpec& northMb = cl.militaryBase;
        for (const auto& bot : ewGame.aiRobots) {
            if (bot->build().robotClass == RobotClass::Titan) {
                titanBot = bot.get();
            } else if (bot->build().robotClass == RobotClass::Large) {
                if (bot->position.x < northMb.center.x - northMb.halfX) largeEast = bot.get();
                else if (bot->position.x > northMb.center.x + northMb.halfX) largeWest = bot.get();
            }
        }
        ewSpawnsOk =
            titanBot != nullptr &&
            titanBot->position.x < -820.0f && titanBot->position.x > -980.0f &&
            std::fabs(titanBot->position.z) < 80.0f &&
            largeEast != nullptr && largeWest != nullptr &&
            std::fabs(largeEast->position.z - northMb.center.z) < 60.0f &&
            std::fabs(largeWest->position.z - northMb.center.z) < 60.0f;

        // Capture visual verification screenshots of East Wasteland, Titan, Craters, Railway, & Large flanks!
        ewGame.cameraController.firstPerson = false;
        ewGame.worldMap.setOpen(false);
        const auto snapView = [&](const Vector3& camPos, const Vector3& target, const char* filename) {
            ewGame.player.position = Vector3{camPos.x, std::max(0.0f, ewGame.arena.terrainGroundHeight(camPos)), camPos.z};
            ewGame.player.rig.position = ewGame.player.position;
            ewGame.camera.position = camPos;
            ewGame.camera.target = target;
            ewGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            // Temporary bright overhead moonlight key so dark no-light ruins & crater bowls
            // are clearly legible in offline visual inspection screenshots (removed immediately).
            const Vector3 midPt = Vector3Lerp(camPos, target, 0.55f);
            const int keyLid = ewGame.lighting.registerPointLight(
                Vector3{midPt.x, 78.0f, midPt.z}, Vector3{0.82f, 0.88f, 1.0f},
                4.2f, 290.0f, false, 0, false);
            ewGame.draw();
            ewGame.draw();
            TakeScreenshot(filename);
            if (keyLid >= 0) ewGame.lighting.unregisterPointLight(keyLid);
        };
        // 1. Titan Class standing in the middle of East Wasteland framed by Titan-deep craters & dark ruins.
        snapView(Vector3{-825.0f, 44.0f, -68.0f}, Vector3{-905.0f, 6.0f, 55.0f},
                 "smoke-east-wasteland-titan-craters.png");
        // 2. Extended raised railway viaduct in East Wasteland with solid piers, flanking roads, & dark ruins.
        snapView(Vector3{-760.0f, 38.0f, -195.0f}, Vector3{-930.0f, 10.0f, -268.0f},
                 "smoke-east-wasteland-railway.png");
        // 3. Large Robot flanking East side of the North Robot Base.
        snapView(Vector3{-262.0f, 22.0f, 408.0f}, Vector3{-200.0f, 9.0f, 470.0f},
                 "smoke-north-base-large-flanks.png");
        // 4. Full World Map overview showing the 600u East Cratered Wasteland & extended railway.
        for (float wz = -800.0f; wz <= 900.0f; wz += 180.0f) {
            for (float wx = -1150.0f; wx <= 550.0f; wx += 180.0f) {
                ewGame.worldMap.revealAround(Vector3{wx, 0.0f, wz});
            }
        }
        ewGame.worldMap.setOpen(true);
        ewGame.draw();
        TakeScreenshot("smoke-east-wasteland-worldmap.png");
        ewGame.worldMap.setOpen(false);
    }
    passed = passed && ewBoundsCratersOk && ewTraverseOk && ewRailwayPiersOk &&
             ewDarkRuinsDebrisOk && ewSpawnsOk;
    TraceLog(LOG_INFO,
             "east-wasteland-craters-smoke: boundsCraters=%d traverse=%d railwayPiers=%d darkRuinsDebris=%d spawns=%d",
             ewBoundsCratersOk, ewTraverseOk, ewRailwayPiersOk, ewDarkRuinsDebrisOk, ewSpawnsOk);

    // Weapon & Mech Part Tier System (Tier 1 Basic vs Tier 2 +20% all stats;
    // 30% chance for Small & Medium AI in New Game at start AND on factory creation).
    bool tierDefs20PctOk = false;
    bool tierNewGame30PctOk = false;
    bool tierFactoryCreate30PctOk = false;
    bool tierPlayerEquipOk = false;
    bool tierSalvageOk = false;
    {
        // 1. Exact +20% stat verification across every Tier 2 weapon & mech part.
        const auto nearEq = [](float a, float b) { return std::fabs(a - b) < 0.05f; };
        const ItemDef& pis1 = Inventory::itemDef(ItemId::LaserPistol);
        const ItemDef& pis2 = Inventory::itemDef(ItemId::LaserPistolT2);
        const ItemDef& rif1 = Inventory::itemDef(ItemId::LaserRifle);
        const ItemDef& rif2 = Inventory::itemDef(ItemId::LaserRifleT2);
        const ItemDef& rkt1 = Inventory::itemDef(ItemId::ShoulderRocketPod);
        const ItemDef& rkt2 = Inventory::itemDef(ItemId::ShoulderRocketPodT2);
        const ItemDef& msl1 = Inventory::itemDef(ItemId::ShoulderMissilePod);
        const ItemDef& msl2 = Inventory::itemDef(ItemId::ShoulderMissilePodT2);
        const ItemDef& hd1 = Inventory::itemDef(ItemId::PartHead);
        const ItemDef& hd2 = Inventory::itemDef(ItemId::PartHeadT2);
        const ItemDef& to1 = Inventory::itemDef(ItemId::PartTorso);
        const ItemDef& to2 = Inventory::itemDef(ItemId::PartTorsoT2);
        const ItemDef& ar1 = Inventory::itemDef(ItemId::PartArm);
        const ItemDef& ar2 = Inventory::itemDef(ItemId::PartArmT2);
        const ItemDef& lg1 = Inventory::itemDef(ItemId::PartLeg);
        const ItemDef& lg2 = Inventory::itemDef(ItemId::PartLegT2);
        const ItemDef& rc1 = Inventory::itemDef(ItemId::PartReactor);
        const ItemDef& rc2 = Inventory::itemDef(ItemId::PartReactorT2);
        const ItemDef& jj1 = Inventory::itemDef(ItemId::PartJumpJets);
        const ItemDef& jj2 = Inventory::itemDef(ItemId::PartJumpJetsT2);
        const DashPartSpec ds2_1 = dashPartSpecSR2();
        const DashPartSpec ds2_2 = dashPartSpecSR2T2();
        const DashPartSpec ds1_1 = dashPartSpecSR1();
        const DashPartSpec ds1_2 = dashPartSpecSR1T2();

        tierDefs20PctOk =
            pis1.tier == 1 && pis2.tier == 2 &&
            nearEq(pis2.weaponDamage, pis1.weaponDamage * 1.20f) &&
            nearEq(pis2.weaponRange, pis1.weaponRange * 1.20f) &&
            nearEq(pis2.weaponEnergyUse, pis1.weaponEnergyUse * 0.80f) &&
            nearEq(rif2.weaponDamage, rif1.weaponDamage * 1.20f) &&
            nearEq(rif2.weaponRange, rif1.weaponRange * 1.20f) &&
            nearEq(rif2.weaponEnergyUse, rif1.weaponEnergyUse * 0.80f) &&
            nearEq(rkt2.weaponDamage, rkt1.weaponDamage * 1.20f) &&
            nearEq(rkt2.weaponRange, rkt1.weaponRange * 1.20f) &&
            nearEq(RocketSystem::kT2SplashDamage, RocketSystem::kSplashDamage * 1.20f) &&
            nearEq(RocketSystem::kT2Cooldown, RocketSystem::kCooldown * 0.80f) &&
            nearEq(msl2.weaponDamage, msl1.weaponDamage * 1.20f) &&
            nearEq(msl2.weaponRange, msl1.weaponRange * 1.20f) &&
            nearEq(RocketSystem::kMissileT2SplashDamage, RocketSystem::kMissileSplashDamage * 1.20f) &&
            nearEq(RocketSystem::kMissileT2Cooldown, RocketSystem::kMissileCooldown * 0.80f) &&
            nearEq(hd2.weaponDamage, hd1.weaponDamage * 1.30f) &&
            nearEq(to2.weaponDamage, to1.weaponDamage * 1.30f) &&
            nearEq(ar2.weaponDamage, ar1.weaponDamage * 1.30f) &&
            nearEq(lg2.weaponDamage, lg1.weaponDamage * 1.30f) &&
            nearEq(rc2.weaponEnergyUse, rc1.weaponEnergyUse * 1.30f) &&
            nearEq(rc2.weaponDamage, rc1.weaponDamage * 1.30f) &&
            nearEq(jj2.weaponEnergyUse, jj1.weaponEnergyUse * 1.30f) &&
            nearEq(jj2.weaponDamage, jj1.weaponDamage * 1.30f) &&
            nearEq(ds2_2.speedUnitsPerSec, ds2_1.speedUnitsPerSec * 1.30f) &&
            nearEq(ds2_2.maxDistanceUnits, ds2_1.maxDistanceUnits * 1.30f) &&
            nearEq(ds2_2.energyCost, ds2_1.energyCost * 0.70f) &&
            nearEq(ds1_2.speedUnitsPerSec, ds1_1.speedUnitsPerSec * 1.30f) &&
            nearEq(ds1_2.maxDistanceUnits, ds1_1.maxDistanceUnits * 1.30f) &&
            nearEq(ds1_2.energyCost, ds1_1.energyCost * 0.70f);

        // 2. New Game (Survival) starting Small & Medium AI have ~30% Tier 2 rate;
        //    Large & Titan stay unaffected; fabricated replacements also follow 30%!
        Game tGame(MatchConfig::survival());
        tGame.smokeMode = true;
        int smMedTotal = 0;
        int smMedTier2 = 0;
        bool largeOrTitanUpgraded = false;
        bool anyStatBoostVerified = false;
        for (const auto& bot : tGame.aiRobots) {
            const RobotClass cls = bot->build().robotClass;
            if (cls == RobotClass::Standard || cls == RobotClass::ScoutSR1 ||
                cls == RobotClass::Heavy) {
                ++smMedTotal;
                if (bot->hasAnyTier2Part()) {
                    ++smMedTier2;
                    const RobotBuild base = buildForClass(cls);
                    const RobotPartTiers& pt = bot->partTiers();
                    if ((pt.torso >= 2 && nearEq(bot->maxShield, base.shield * 1.30f)) ||
                        (pt.reactor >= 2 && nearEq(bot->maxEnergy, base.maxEnergy * 1.30f)) ||
                        (pt.handWeapon >= 2 && nearEq(bot->build().weaponDamage, base.weaponDamage * 1.20f)) ||
                        (pt.head >= 2 && nearEq(bot->parts[static_cast<int>(RobotPart::Head)].max, base.headHealth * 1.30f)) ||
                        (pt.armL >= 2 && nearEq(bot->parts[static_cast<int>(RobotPart::ArmL)].max, base.armHealth * 1.30f)) ||
                        (pt.legL >= 2 && nearEq(bot->parts[static_cast<int>(RobotPart::LegL)].max, base.legHealth * 1.30f)) ||
                        (pt.jumpJets >= 2 && nearEq(bot->maxJumpjetFuel(), base.maxJumpjetFuel * 1.30f)) ||
                        (pt.dash >= 2 && nearEq(bot->dashPart().speedUnitsPerSec, base.dashPart.speedUnitsPerSec * 1.30f))) {
                        anyStatBoostVerified = true;
                    }
                }
            } else if (bot->hasAnyTier2Part()) {
                largeOrTitanUpgraded = true;
            }
        }
        const float initRatio =
            smMedTotal > 0 ? static_cast<float>(smMedTier2) / static_cast<float>(smMedTotal) : 0.0f;
        tierNewGame30PctOk = smMedTotal >= 30 && initRatio >= 0.25f && initRatio <= 0.35f &&
                             !largeOrTitanUpgraded && anyStatBoostVerified;

        // Spawn 20 factory replacement Small/Medium robots and verify 30% Tier 2 creation rate!
        int facTier2 = 0;
        for (int k = 0; k < 20; ++k) {
            MilitaryBaseSystem::CompletedOrder ord{};
            ord.robotClass = (k % 3 == 0) ? RobotClass::Heavy
                                          : ((k % 3 == 1) ? RobotClass::ScoutSR1 : RobotClass::Standard);
            ord.spawnPosition = Vector3{0.0f, 0.0f, 400.0f};
            ord.targetPosition = Vector3{0.0f, 0.0f, 200.0f};
            AIRobot* made = tGame.spawnFactoryReplacement(ord, kEnemyTeam);
            if (made != nullptr && made->hasAnyTier2Part()) ++facTier2;
        }
        tierFactoryCreate30PctOk = (facTier2 == 6);  // exact 30% of 20

        // 3. Equip Tier 2 weapons & mech parts onto PlayerRobot at Factory Terminal and verify +20% stats!
        tGame.inventory.clear();
        tGame.inventory.addItem(ItemId::LaserPistolT2, Inventory::itemDef(ItemId::LaserPistolT2).unitWeightTons);
        tGame.inventory.addItem(ItemId::ShoulderRocketPodT2, Inventory::itemDef(ItemId::ShoulderRocketPodT2).unitWeightTons);
        tGame.inventory.addItem(ItemId::ShoulderMissilePodT2, Inventory::itemDef(ItemId::ShoulderMissilePodT2).unitWeightTons);
        tGame.inventory.addItem(ItemId::PartHeadT2, Inventory::itemDef(ItemId::PartHeadT2).unitWeightTons);
        tGame.inventory.addItem(ItemId::PartJumpJetsT2, Inventory::itemDef(ItemId::PartJumpJetsT2).unitWeightTons);
        tGame.inventory.addItem(ItemId::PartDashSR2T2, Inventory::itemDef(ItemId::PartDashSR2T2).unitWeightTons);
        const float baseHeadMax = tGame.player.parts[static_cast<int>(RobotPart::Head)].max;
        const float baseJetFuel = tGame.player.maxJumpjetFuel();
        const float baseDashSpd = tGame.player.dashPart().speedUnitsPerSec;
        tGame.mechLoadout.openFactoryTerminal("TEST SMALL ROBOT FACTORY");
        // Capture visual screenshot of Tier 2 items (with gold T2 badges) in Inventory + Factory Terminal!
        tGame.inventory.setOpen(true);
        tGame.mechLoadout.setForcedHoverSlot(static_cast<int>(MechLoadout::Slot::RightHand));
        tGame.draw();
        tGame.draw();
        TakeScreenshot("smoke-tier2-inventory-loadout.png");
        tGame.mechLoadout.setForcedHoverSlot(-1);

        const bool eqP2 = tGame.mechLoadout.equipFromInventorySlot(0, MechLoadout::Slot::RightHand, tGame.inventory, nullptr, true, &tGame.player);
        const bool eqRkt2 = tGame.mechLoadout.equipFromInventorySlot(1, MechLoadout::Slot::RightShoulder, tGame.inventory, nullptr, true, &tGame.player);
        const bool eqMsl2 = tGame.mechLoadout.equipFromInventorySlot(2, MechLoadout::Slot::LeftShoulder, tGame.inventory, nullptr, true, &tGame.player);
        const bool eqHd2 = tGame.mechLoadout.equipFromInventorySlot(3, MechLoadout::Slot::Head, tGame.inventory, nullptr, true, &tGame.player);
        const bool eqJj2 = tGame.mechLoadout.equipFromInventorySlot(4, MechLoadout::Slot::JumpJets, tGame.inventory, nullptr, true, &tGame.player);
        const bool eqDs2 = tGame.mechLoadout.equipFromInventorySlot(5, MechLoadout::Slot::DashDrive, tGame.inventory, nullptr, true, &tGame.player);
        tGame.mechLoadout.syncToRobot(tGame.player);
        tGame.mechLoadout.closeFactoryTerminal();
        tGame.inventory.setOpen(false);
        tierPlayerEquipOk =
            eqP2 && eqRkt2 && eqMsl2 && eqHd2 && eqJj2 && eqDs2 &&
            nearEq(tGame.player.parts[static_cast<int>(RobotPart::Head)].max, baseHeadMax * 1.30f) &&
            nearEq(tGame.player.maxJumpjetFuel(), baseJetFuel * 1.30f) &&
            nearEq(tGame.player.dashPart().speedUnitsPerSec, baseDashSpd * 1.30f) &&
            tGame.mechLoadout.hasTier2ShoulderRocket() &&
            tGame.mechLoadout.hasTier2ShoulderMissile();

        // 4. Destroyed Medium AI with Tier 2 Rifle drops LaserRifleT2 & Tier 2 mech parts!
        DamageSystem salDs;
        AIRobot t2Med(salDs, nullptr, RobotClass::Heavy);
        RobotPartTiers allT2{};
        allT2.head = allT2.torso = allT2.armL = allT2.armR = allT2.legL = allT2.legR =
            allT2.reactor = allT2.jumpJets = allT2.dash = allT2.handWeapon = 2;
        t2Med.applyTieredLoadout(allT2);
        t2Med.setDeathCause(RobotDeathCause::TorsoExploded);
        SalvageSystem salSys;
        salSys.setPartDropChance(1.0f);
        salSys.spawnFromRobot(t2Med, nullptr, nullptr, nullptr);
        bool droppedT2Rifle = false;
        bool droppedT2Part = false;
        for (const SalvageSystem::SalvageWreck& w : salSys.wrecks()) {
            if (w.itemId == ItemId::LaserRifleT2) droppedT2Rifle = true;
            if (Inventory::isTier2Item(w.lootPartId)) droppedT2Part = true;
        }
        tierSalvageOk = droppedT2Rifle && droppedT2Part;
    }
    passed = passed && tierDefs20PctOk && tierNewGame30PctOk &&
             tierFactoryCreate30PctOk && tierPlayerEquipOk && tierSalvageOk;
    TraceLog(LOG_INFO,
             "tier-system-smoke: defs20=%d newGame30=%d factory30=%d playerEquip=%d salvage=%d",
             tierDefs20PctOk, tierNewGame30PctOk, tierFactoryCreate30PctOk,
             tierPlayerEquipOk, tierSalvageOk);

    // Skirmish Allied AI Formation Follow & [E] Stay/Sentry vs Follow Command Menu smoke test.
    bool skAllyStartFollowOk = false;
    bool skAllyFormationMoveOk = false;
    bool skAllyInteractMenuOk = false;
    bool skAllySentryAttackOk = false;
    bool skAllyReFollowOk = false;
    {
        Game skGame(MatchConfig::team(3, 2));
        skGame.smokeMode = true;

        std::vector<AIRobot*> allies;
        AIRobot* enemy0 = nullptr;
        for (const auto& bot : skGame.aiRobots) {
            if (bot->teamId == kPlayerTeam) allies.push_back(bot.get());
            else if (enemy0 == nullptr) enemy0 = bot.get();
        }
        // 1. All 3 allied AI start in Follow mode with distinct formation slots!
        skAllyStartFollowOk =
            allies.size() == 3 &&
            allies[0]->isPlayerCompanion() &&
            allies[0]->companionMode() == AllyCommandMode::Follow &&
            allies[1]->companionMode() == AllyCommandMode::Follow &&
            allies[2]->companionMode() == AllyCommandMode::Follow;
        const Vector3 slot0 = skGame.skirmishFormationSlotPos(0);
        const Vector3 slot1 = skGame.skirmishFormationSlotPos(1);
        const Vector3 slot2 = skGame.skirmishFormationSlotPos(2);
        skAllyStartFollowOk = skAllyStartFollowOk &&
                              Vector3Distance(slot0, slot1) > 12.0f &&
                              Vector3Distance(slot0, slot2) > 8.0f &&
                              Vector3Distance(slot1, slot2) > 12.0f;

        // 2. Move the player forward along the South avenue: allied squad follows into formation!
        const Vector3 startPos0 = allies[0]->position;
        const Vector3 startPos1 = allies[1]->position;
        skGame.player.position = Vector3Add(skGame.player.position, Vector3{0.0f, 0.0f, 42.0f});
        skGame.player.yaw = 0.0f;
        skGame.player.rig.position = skGame.player.position;
        skGame.player.rig.yaw = 0.0f;
        for (int f = 0; f < 240; ++f) skGame.frame(kSmokeDelta);
        const float afterDist0 = Vector3Distance(allies[0]->position, skGame.skirmishFormationSlotPos(0));
        const float afterDist1 = Vector3Distance(allies[1]->position, skGame.skirmishFormationSlotPos(1));
        const float moved0 = Vector3Distance(allies[0]->position, startPos0);
        const float moved1 = Vector3Distance(allies[1]->position, startPos1);
        const float allySep01 = Vector3Distance(allies[0]->position, allies[1]->position);
        skAllyFormationMoveOk = moved0 > 24.0f && moved1 > 24.0f &&
                                afterDist0 < 8.5f && afterDist1 < 8.5f &&
                                allySep01 > 8.0f;

        // 3. Walk up in front of Ally #1 (facing South toward Ally #1 & squad behind),
        //    verify [E] prompt & Command Menu, and capture screenshot!
        skGame.player.position = Vector3Add(allies[0]->position, Vector3{0.0f, 0.0f, 6.0f});
        skGame.player.yaw = PI;
        skGame.player.rig.position = skGame.player.position;
        skGame.player.rig.yaw = PI;
        skGame.cameraController.firstPerson = true;
        skGame.cameraController.yaw = PI;
        skGame.cameraController.pitch = 0.02f;
        skGame.cameraController.syncTransformAndAim();
        int nearbyNum = 0;
        AIRobot* nearby = skGame.findNearbySkirmishAlly(&nearbyNum);
        skGame.openSkirmishAllyMenu(nearby, nearbyNum);
        skGame.draw();
        skGame.draw();
        TakeScreenshot("smoke-skirmish-ally-command-menu.png");
        skAllyInteractMenuOk = nearby == allies[0] && nearbyNum == 1 &&
                               skGame.isSkirmishAllyMenuOpen();
        skGame.closeSkirmishAllyMenu();

        // 4. Command Ally #1 to STAY / SENTRY: it stays anchored while player moves away,
        //    and actively attacks an enemy placed in range!
        skGame.commandSkirmishAlly(allies[0], AllyCommandMode::Sentry);
        const Vector3 sentryAnchor = allies[0]->position;
        skGame.player.position = Vector3{0.0f, 0.0f, -400.0f};
        skGame.player.rig.position = skGame.player.position;
        int sentryShots = 0;
        allies[0]->onFire([&](const LaserShot&) { ++sentryShots; });
        if (enemy0 != nullptr) {
            enemy0->position = Vector3Add(sentryAnchor, Vector3{0.0f, 0.0f, 38.0f});
            enemy0->rig.position = enemy0->position;
        }
        for (int f = 0; f < 90; ++f) skGame.frame(kSmokeDelta);
        const float sentryDrift = Vector3Distance(allies[0]->position, sentryAnchor);
        skAllySentryAttackOk =
            skGame.skirmishAllyMode(allies[0]) == AllyCommandMode::Sentry &&
            sentryDrift < 1.0f && sentryShots > 0;

        // 5. Command Ally #1 back to FOLLOW: it leaves its sentry post and follows the player!
        skGame.commandSkirmishAlly(allies[0], AllyCommandMode::Follow);
        for (int f = 0; f < 120; ++f) skGame.frame(kSmokeDelta);
        skAllyReFollowOk =
            skGame.skirmishAllyMode(allies[0]) == AllyCommandMode::Follow &&
            Vector3Distance(allies[0]->position, sentryAnchor) > 8.0f;
    }
    passed = passed && skAllyStartFollowOk && skAllyFormationMoveOk &&
             skAllyInteractMenuOk && skAllySentryAttackOk && skAllyReFollowOk;
    TraceLog(LOG_INFO,
             "skirmish-ally-formation-smoke: startFollow=%d formation=%d menu=%d sentryAttack=%d reFollow=%d",
             skAllyStartFollowOk, skAllyFormationMoveOk, skAllyInteractMenuOk,
             skAllySentryAttackOk, skAllyReFollowOk);

    // Skirmish Per-Slot Robot Class Selector (Left = Allied Slots, Right = Enemy Slots;
    // SR1, SR2, Medium, Large, Titan + OPEN) & Spawn Verification smoke test.
    bool skMenuSlotsOk = false;
    bool skTeamSpawnClassesOk = false;
    bool skFfaSpawnClassesOk = false;
    {
        SkirmishMenu menu;
        menu.setMode(MatchMode::Team);
        // Configure Left (Allied) slots with SR1, Medium, Large, Titan and leave 2 OPEN.
        menu.setAlliedSlot(0, SkirmishRobotClass::SR1);
        menu.setAlliedSlot(1, SkirmishRobotClass::Medium);
        menu.setAlliedSlot(2, SkirmishRobotClass::Large);
        menu.setAlliedSlot(3, SkirmishRobotClass::Titan);
        menu.setAlliedSlot(4, std::nullopt);
        menu.setAlliedSlot(5, std::nullopt);
        // Configure Right (Enemy) slots with all 5 classes + 2 OPEN slots.
        menu.setEnemySlot(0, SkirmishRobotClass::SR1);
        menu.setEnemySlot(1, SkirmishRobotClass::SR2);
        menu.setEnemySlot(2, SkirmishRobotClass::Medium);
        menu.setEnemySlot(3, SkirmishRobotClass::Large);
        menu.setEnemySlot(4, SkirmishRobotClass::Titan);
        menu.setEnemySlot(5, std::nullopt);
        menu.setEnemySlot(6, std::nullopt);

        // Render and capture the Skirmish Left/Right slot selector UI!
        BeginDrawing();
        menu.draw();
        EndDrawing();
        BeginDrawing();
        menu.draw();
        EndDrawing();
        TakeScreenshot("smoke-skirmish-menu-slots.png");

        const MatchConfig cfg = menu.config();
        // Also verify minimum-1-enemy guard works when clearing slots.
        SkirmishMenu minGuardMenu;
        minGuardMenu.setEnemySlot(1, std::nullopt);
        minGuardMenu.setEnemySlot(0, std::nullopt);  // must keep at least 1 enemy
        const bool minGuardOk = minGuardMenu.config().enemyAiCount == 1;

        skMenuSlotsOk =
            minGuardOk &&
            cfg.isTeamMode() &&
            cfg.alliedAiCount == 4 &&
            cfg.enemyAiCount == 5 &&
            cfg.aiRobotType(0) == SkirmishRobotClass::SR1 &&
            cfg.aiRobotType(1) == SkirmishRobotClass::Medium &&
            cfg.aiRobotType(2) == SkirmishRobotClass::Large &&
            cfg.aiRobotType(3) == SkirmishRobotClass::Titan &&
            cfg.aiRobotType(4) == SkirmishRobotClass::SR1 &&
            cfg.aiRobotType(5) == SkirmishRobotClass::SR2 &&
            cfg.aiRobotType(6) == SkirmishRobotClass::Medium &&
            cfg.aiRobotType(7) == SkirmishRobotClass::Large &&
            cfg.aiRobotType(8) == SkirmishRobotClass::Titan;

        // Launch Team Skirmish match from the menu config and verify every spawned class!
        Game customTeam(cfg);
        customTeam.smokeMode = true;
        if (customTeam.aiRobots.size() == 9) {
            skTeamSpawnClassesOk =
                customTeam.aiRobots[0]->teamId == kPlayerTeam &&
                customTeam.aiRobots[0]->build().robotClass == RobotClass::ScoutSR1 &&
                customTeam.aiRobots[1]->teamId == kPlayerTeam &&
                customTeam.aiRobots[1]->build().robotClass == RobotClass::Heavy &&
                customTeam.aiRobots[2]->teamId == kPlayerTeam &&
                customTeam.aiRobots[2]->build().robotClass == RobotClass::Large &&
                customTeam.aiRobots[3]->teamId == kPlayerTeam &&
                customTeam.aiRobots[3]->build().robotClass == RobotClass::Titan &&
                customTeam.aiRobots[3]->build().weaponLoadout == WeaponLoadout::DualGatlings &&
                customTeam.aiRobots[3]->build().shoulderArtillery &&
                customTeam.aiRobots[3]->build().shoulderTurret &&
                customTeam.aiRobots[3]->isPlayerCompanion() &&
                customTeam.aiRobots[3]->companionMode() == AllyCommandMode::Follow &&
                customTeam.aiRobots[4]->teamId == kEnemyTeam &&
                customTeam.aiRobots[4]->build().robotClass == RobotClass::ScoutSR1 &&
                customTeam.aiRobots[5]->teamId == kEnemyTeam &&
                customTeam.aiRobots[5]->build().robotClass == RobotClass::Standard &&
                customTeam.aiRobots[6]->teamId == kEnemyTeam &&
                customTeam.aiRobots[6]->build().robotClass == RobotClass::Heavy &&
                customTeam.aiRobots[7]->teamId == kEnemyTeam &&
                customTeam.aiRobots[7]->build().robotClass == RobotClass::Large &&
                customTeam.aiRobots[8]->teamId == kEnemyTeam &&
                customTeam.aiRobots[8]->build().robotClass == RobotClass::Titan;
        }

        // Verify FFA custom slot classes too (SR1 + Large + Titan).
        menu.setMode(MatchMode::FFA);
        menu.setFfaSlot(0, SkirmishRobotClass::SR1);
        menu.setFfaSlot(1, SkirmishRobotClass::Large);
        menu.setFfaSlot(2, SkirmishRobotClass::Titan);
        for (int s = 3; s < kMaxAiRobots; ++s) menu.setFfaSlot(s, std::nullopt);
        Game customFfa(menu.config());
        customFfa.smokeMode = true;
        if (customFfa.aiRobots.size() == 3) {
            skFfaSpawnClassesOk =
                customFfa.aiRobots[0]->build().robotClass == RobotClass::ScoutSR1 &&
                customFfa.aiRobots[1]->build().robotClass == RobotClass::Large &&
                customFfa.aiRobots[2]->build().robotClass == RobotClass::Titan;
        }
    }
    passed = passed && skMenuSlotsOk && skTeamSpawnClassesOk && skFfaSpawnClassesOk;
    TraceLog(LOG_INFO,
             "skirmish-robot-selector-smoke: menuSlots=%d teamClasses=%d ffaClasses=%d",
             skMenuSlotsOk, skTeamSpawnClassesOk, skFfaSpawnClassesOk);

    // Robot Real Map Lighting (zero fake robot ambient/IBL) & F1 Player Robot Lights Toggle smoke test.
    bool robotZeroAmbientOk = false;
    bool robotMapLightRespOk = false;
    bool playerF1ToggleOk = false;
    {
        // 1. Render a robot mesh with 0 map lights -> must be completely dark (zero self-lit ambient/IBL).
        //    Then add a real red map light -> robot must light up strongly and pick up the red light color!
        LightingSystem rlLs;
        rlLs.init();
        RobotRig testRig(standardBuild());
        testRig.setShader(rlLs.getShader());
        testRig.setMetalTexture(rlLs.robotMetalTexture(), &rlLs.robotMetalNormalTexture());
        testRig.setWeaponTexture(rlLs.weaponMetalTexture(), &rlLs.weaponMetalNormalTexture());
        testRig.position = Vector3{0.0f, 0.0f, 0.0f};
        testRig.yaw = 0.0f;
        testRig.pelvisYaw = 0.0f;
        testRig.visible = true;

        constexpr int kProbeW = 160;
        constexpr int kProbeH = 160;
        RenderTexture2D probeRt = LoadRenderTexture(kProbeW, kProbeH);
        Camera3D pCam{};
        pCam.position = Vector3{0.0f, 3.0f, 7.5f};
        pCam.target = Vector3{0.0f, 2.8f, 0.0f};
        pCam.up = Vector3{0.0f, 1.0f, 0.0f};
        pCam.fovy = 42.0f;
        pCam.projection = CAMERA_PERSPECTIVE;
        const geom::Frustum pFrust = geom::Frustum::fromCamera(pCam, 1.0f);

        auto measureRig = [&](int& outMaxR, int& outMaxG, int& outMaxB,
                              long long& outSumR, long long& outSumB) {
            outMaxR = outMaxG = outMaxB = 0;
            outSumR = outSumB = 0;
            rlLs.update(kSmokeDelta);
            BeginTextureMode(probeRt);
            ClearBackground(BLACK);
            BeginMode3D(pCam);
            rlLs.beginLighting(pCam, &pFrust, kProbeW, kProbeH);
            rlLs.endWorldPass();
            rlLs.bindRobotMetalMaterial(kRobotSurfaceMetallic, kRobotSurfaceRoughness,
                                        1.0f, 0.56f);
            testRig.draw();
            rlLs.clearNormalMap();
            rlLs.endLighting();
            EndMode3D();
            EndTextureMode();
            Image img = LoadImageFromTexture(probeRt.texture);
            Color* px = LoadImageColors(img);
            if (px != nullptr) {
                for (int i = 0; i < img.width * img.height; ++i) {
                    outMaxR = std::max(outMaxR, static_cast<int>(px[i].r));
                    outMaxG = std::max(outMaxG, static_cast<int>(px[i].g));
                    outMaxB = std::max(outMaxB, static_cast<int>(px[i].b));
                    outSumR += px[i].r;
                    outSumB += px[i].b;
                }
                UnloadImageColors(px);
            }
            UnloadImage(img);
        };

        int darkR = 0, darkG = 0, darkB = 0;
        long long darkSumR = 0, darkSumB = 0;
        measureRig(darkR, darkG, darkB, darkSumR, darkSumB);
        robotZeroAmbientOk = (darkR <= 2 && darkG <= 2 && darkB <= 2);

        // Add a real red point light right in front of the robot and re-measure.
        rlLs.registerPointLight(Vector3{1.5f, 3.8f, 4.5f}, Vector3{1.0f, 0.12f, 0.10f},
                                6.5f, 24.0f, false, 0, false);
        int litR = 0, litG = 0, litB = 0;
        long long litSumR = 0, litSumB = 0;
        measureRig(litR, litG, litB, litSumR, litSumB);
        robotMapLightRespOk = (litR >= 100 && litSumR > litSumB * 2);
        UnloadRenderTexture(probeRt);

        // 2. Verify F1 toggles all player robot lights OFF and back ON in both 1st & 3rd person,
        //    and capture side-by-side comparison screenshots!
        Game ltGame(MatchConfig::duel());
        ltGame.smokeMode = true;
        ltGame.cameraController.firstPerson = false;
        ltGame.frame(kSmokeDelta);
        bool glowOnTp = true;
        for (int id : ltGame.playerGlowLightIds_) {
            if (id < 0) glowOnTp = false;
        }
        const bool onTpOk = ltGame.playerLightsEnabled() &&
                            ltGame.playerHeadlightId_ >= 0 && glowOnTp;
        ltGame.draw();
        ltGame.draw();
        TakeScreenshot("smoke-robot-lights-on.png");

        // Press F1 -> turn player robot lights OFF!
        ltGame.input.setLightsToggleState(true);
        ltGame.frame(kSmokeDelta);
        bool glowOffTp = true;
        for (int id : ltGame.playerGlowLightIds_) {
            if (id >= 0) glowOffTp = false;
        }
        const bool offTpOk = !ltGame.playerLightsEnabled() &&
                             ltGame.playerHeadlightId_ < 0 &&
                             ltGame.playerFpArmLightId_ < 0 &&
                             ltGame.playerFpArmOmniId_ < 0 && glowOffTp;
        ltGame.draw();
        ltGame.draw();
        TakeScreenshot("smoke-robot-lights-off.png");

        // Switch to 1st person while OFF -> FP arm lights must STAY OFF!
        ltGame.cameraController.firstPerson = true;
        ltGame.frame(kSmokeDelta);
        const bool offFpOk = !ltGame.playerLightsEnabled() &&
                             ltGame.playerHeadlightId_ < 0 &&
                             ltGame.playerFpArmLightId_ < 0 &&
                             ltGame.playerFpArmOmniId_ < 0;

        // Press F1 again -> turn player robot lights back ON!
        ltGame.input.setLightsToggleState(true);
        ltGame.frame(kSmokeDelta);
        const bool backOnFpOk = ltGame.playerLightsEnabled() &&
                                ltGame.playerHeadlightId_ >= 0 &&
                                ltGame.playerFpArmLightId_ >= 0 &&
                                ltGame.playerFpArmOmniId_ >= 0;

        playerF1ToggleOk = onTpOk && offTpOk && offFpOk && backOnFpOk;
    }
    passed = passed && robotZeroAmbientOk && robotMapLightRespOk && playerF1ToggleOk;
    TraceLog(LOG_INFO,
             "robot-map-lighting-f1-smoke: zeroAmbient=%d mapLightResp=%d f1Toggle=%d",
             robotZeroAmbientOk, robotMapLightRespOk, playerF1ToggleOk);

    // Robot Feet Ground Clearance (all 5 classes across idle, walk, crouch, dash +
    // road/sidewalk/foundation/floor top surfaces) smoke test.
    bool feetAllClassesOk = true;
    bool feetSurfacesOk = false;
    {
        // 1. Verify all 5 robot classes keep foot soles >= 0.0 (never below ground)
        //    across idle, full walk cycle, aiming side-step, crouch, and grounded dash!
        const RobotClass allClasses[5] = {
            RobotClass::ScoutSR1, RobotClass::Standard, RobotClass::Heavy,
            RobotClass::Large,    RobotClass::Titan,
        };
        for (RobotClass cls : allClasses) {
            RobotRig rig(buildForClass(cls));
            rig.position = Vector3{0.0f, 0.0f, 0.0f};
            // Idle check: standing foot sole sits flush at ~0.0 (within 0.02u).
            const float idleBottom =
                rig.minIntactFootBottomLocalY() + rig.effectiveVisualYOffset();
            if (idleBottom < -1e-4f || idleBottom > 0.04f) feetAllClassesOk = false;

            // Walk + side-step cycle check across 24 phases.
            for (int p = 0; p < 24; ++p) {
                rig.poseWalk(static_cast<float>(p) * 0.28f, (p % 2 == 0) ? 0.0f : 1.0f);
                const float walkBottom =
                    rig.minIntactFootBottomLocalY() + rig.effectiveVisualYOffset();
                if (walkBottom < -1e-4f) feetAllClassesOk = false;
            }

            // Grounded crouch check.
            rig.setCrouched(true);
            for (int f = 0; f < 40; ++f) {
                rig.updateJumpAnimation(kSmokeDelta);
                rig.poseJump();
                const float crouchBottom =
                    rig.minIntactFootBottomLocalY() + rig.effectiveVisualYOffset();
                if (crouchBottom < -1e-4f) feetAllClassesOk = false;
            }
            rig.setCrouched(false);

            // Grounded dash check.
            rig.setDashing(true);
            for (int f = 0; f < 25; ++f) {
                rig.updateJumpAnimation(kSmokeDelta);
                rig.poseJump();
                const float dashBottom =
                    rig.minIntactFootBottomLocalY() + rig.effectiveVisualYOffset();
                if (dashBottom < -1e-4f) feetAllClassesOk = false;
            }
        }

        // 2. Verify road, sidewalk, and building foundation surfaces elevate robots cleanly
        //    so feet stand ON TOP of asphalt, sidewalks, and foundations, plus capture a
        //    low-angle close-up screenshot of robots walking on the road & floor!
        Game fGame(MatchConfig::duel());
        fGame.smokeMode = true;
        // North Avenue centerline at (0, 0, 125) outside Central Tower/Ring -> road top ~0.038..0.044u
        const float roadY = fGame.arena.floorGroundHeight(Vector3{0.0f, 0.0f, 125.0f}, 0.0f, 0.5f);
        // Sidewalk right beside North Avenue (road half-width 8.0u + 1.2u onto concrete sidewalk)
        const float sidewalkY = fGame.arena.floorGroundHeight(Vector3{9.2f, 0.0f, 125.0f}, 0.0f, 0.5f);
        // Building foundation top (~0.60u) when stepping/standing on top of a building foundation!
        float foundY = 0.0f;
        for (const Building& b : fGame.buildings) {
            for (const auto& p : b.pieces) {
                if (p && p->type == PieceType::Foundation && p->health > 0.0f) {
                    const float top = p->center.y + p->half.y;
                    const float h = fGame.arena.floorGroundHeight(
                        Vector3{p->center.x, top, p->center.z}, top, 0.5f);
                    if (h >= top - 0.02f) {
                        foundY = h;
                        break;
                    }
                }
            }
            if (foundY > 0.4f) break;
        }
        feetSurfacesOk = (roadY >= 0.03f && roadY <= 0.06f) &&
                         (sidewalkY >= 0.14f && sidewalkY <= 0.20f) &&
                         (foundY >= 0.55f);

        // Low-angle visual verification screenshot of player + AI walking on the road
        // with full feet clearly visible above the asphalt!
        fGame.player.position = Vector3{0.0f, roadY, 122.0f};
        fGame.player.yaw = 0.0f;
        fGame.player.rig.position = fGame.player.position;
        fGame.player.rig.yaw = 0.0f;
        fGame.player.rig.pelvisYaw = 0.0f;
        fGame.player.rig.poseWalk(0.95f, 0.0f);
        if (!fGame.aiRobots.empty()) {
            fGame.aiRobots[0]->position = Vector3{4.5f, roadY, 130.0f};
            fGame.aiRobots[0]->yaw = PI;
            fGame.aiRobots[0]->rig.position = fGame.aiRobots[0]->position;
            fGame.aiRobots[0]->rig.yaw = PI;
            fGame.aiRobots[0]->rig.pelvisYaw = PI;
            fGame.aiRobots[0]->rig.poseWalk(1.4f, 0.0f);
        }
        fGame.cameraController.firstPerson = false;
        fGame.camera.position = Vector3{-6.5f, 2.2f, 133.0f};
        fGame.camera.target = Vector3{1.8f, 1.4f, 125.0f};
        fGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
        fGame.camera.fovy = 52.0f;
        fGame.lighting.registerPointLight(Vector3{-4.0f, 6.0f, 128.0f},
                                          Vector3{1.0f, 0.88f, 0.72f}, 9.0f, 36.0f,
                                          false, 0, false);
        fGame.updateHeadlights();
        fGame.lighting.update(kSmokeDelta);
        fGame.draw();
        fGame.draw();
        TakeScreenshot("smoke-robot-feet-grounded.png");
    }
    passed = passed && feetAllClassesOk && feetSurfacesOk;
    TraceLog(LOG_INFO,
             "robot-feet-ground-smoke: allClasses=%d surfaces=%d",
             feetAllClassesOk, feetSurfacesOk);

    // 4 Diagonal Raised Highway Extensions (NW, NE, SE, SW):
    //   - Curved trumpet corners where each spur meets the circular/oval highway
    //   - Buildings shifted cleanly out of the path of all 4 new sections
    //   - Collapsed broken highway slabs + rubble at all 4 map edges
    //   - Zero support pillars standing in the middle of any road underneath
    bool spursCountWalkOk = false;
    bool spursNoBldOverlapOk = false;
    bool spursCollapsedEndsOk = false;
    bool spursPillarsOffRoadsOk = false;
    {
        Game spGame(MatchConfig::survival());
        spGame.smokeMode = true;
        const auto& spurs = spGame.cityLayout.highway.spurs;

        // 1. All 4 diagonal spurs exist (NW, NE, SE, SW) and have walkable deck + curved merge!
        bool allWalkable = (spurs.size() == 4);
        int collapsedSlabsFound = 0;
        for (const HighwaySpurSpec& s : spurs) {
            const float dx = s.end.x - s.start.x;
            const float dz = s.end.z - s.start.z;
            const float len = std::hypot(dx, dz);
            const Vector3 midDeck{s.start.x + dx * 0.45f, 9.6f, s.start.z + dz * 0.45f};
            const float midH = spGame.highway.groundHeight(midDeck, 9.6f, 0.5f);
            // Also sample curved flare apron off to the side near the oval junction.
            const float ux = dx / std::max(1.0f, len);
            const float uz = dz / std::max(1.0f, len);
            const float rxP = uz;
            const float rzP = -ux;
            const Vector3 flareProbe{
                s.start.x + ux * 20.0f + rxP * (s.width * 0.5f + 2.5f),
                9.6f,
                s.start.z + uz * 20.0f + rzP * (s.width * 0.5f + 2.5f),
            };
            const float flareH = spGame.highway.groundHeight(flareProbe, 9.6f, 0.5f);
            if (len < 150.0f || std::fabs(midH - 9.6f) > 0.25f ||
                std::fabs(flareH - 9.6f) > 0.25f) {
                allWalkable = false;
            }
            // Count collapsed pitched rubble slabs near this spur's map-edge end!
            bool hasEdgeCollapse = false;
            for (const auto& p : spGame.highway.building.pieces) {
                if (!p || p->type != PieceType::Rubble) continue;
                if (std::hypot(p->center.x - s.end.x, p->center.z - s.end.z) <
                    s.collapsedEndLength + 12.0f &&
                    std::fabs(p->fallPitch) > 0.2f) {
                    hasEdgeCollapse = true;
                    break;
                }
            }
            if (hasEdgeCollapse) ++collapsedSlabsFound;
        }
        spursCountWalkOk = allWalkable;
        spursCollapsedEndsOk = (collapsedSlabsFound == 4);

        // 2. Zero buildings intersect ANY of the 4 diagonal highway spurs!
        bool anyBldHit = false;
        for (const BuildingSpec& b : spGame.cityLayout.buildings) {
            if (b.isLandmark) continue;
            if (buildingOverlapsHighway(b, spGame.cityLayout.highway, 0.5f)) {
                anyBldHit = true;
                break;
            }
        }
        spursNoBldOverlapOk = !anyBldHit;

        // 3. Zero highway pillars (including all 4 new diagonal spurs) sit on any ground road!
        int totalPillars = 0;
        int pillarsOnRoad = 0;
        for (const auto& p : spGame.highway.building.pieces) {
            if (!p || p->type != PieceType::Pillar) continue;
            ++totalPillars;
            bool onRd = false;
            for (const CityRoad& rd : spGame.cityLayout.roads) {
                if (geom::pointNearObbXz(p->center, 0.5f, rd.center, rd.half, rd.yaw)) {
                    onRd = true;
                    break;
                }
            }
            if (!onRd && spGame.cityLayout.circularRoad.enabled) {
                const float r = std::hypot(
                    p->center.x - spGame.cityLayout.circularRoad.center.x,
                    p->center.z - spGame.cityLayout.circularRoad.center.z);
                if (std::fabs(r - spGame.cityLayout.circularRoad.radius) <
                    spGame.cityLayout.circularRoad.halfWidth + 0.5f) {
                    onRd = true;
                }
            }
            if (onRd) ++pillarsOnRoad;
        }
        spursPillarsOffRoadsOk = (totalPillars >= 180 && pillarsOnRoad == 0);

        // Visual verification screenshots:
        // (a) Curved NW corner junction meeting the oval highway
        if (!spurs.empty()) {
            const HighwaySpurSpec& nw = spurs[0];
            spGame.cameraController.firstPerson = false;
            spGame.camera.position = Vector3{nw.start.x + 64.0f, 52.0f, nw.start.z - 28.0f};
            spGame.camera.target = Vector3{nw.start.x + 22.0f, 9.6f, nw.start.z + 22.0f};
            spGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            spGame.camera.fovy = 62.0f;
            spGame.lighting.registerPointLight(
                Vector3{nw.start.x + 20.0f, 38.0f, nw.start.z + 20.0f},
                Vector3{0.92f, 0.94f, 1.0f}, 18.0f, 140.0f, false, 0, false);
            spGame.lighting.update(kSmokeDelta);
            spGame.draw();
            spGame.draw();
            TakeScreenshot("smoke-highway-corner-junction.png");

            // (b) Collapsed broken highway section where the NW spur meets the West map edge!
            spGame.camera.position = Vector3{nw.end.x - 56.0f, 26.0f, nw.end.z - 12.0f};
            spGame.camera.target = Vector3{nw.end.x - 10.0f, 5.0f, nw.end.z - 10.0f};
            spGame.lighting.registerPointLight(
                Vector3{nw.end.x - 24.0f, 28.0f, nw.end.z - 18.0f},
                Vector3{1.0f, 0.88f, 0.72f}, 16.0f, 120.0f, false, 0, false);
            spGame.lighting.update(kSmokeDelta);
            spGame.draw();
            spGame.draw();
            TakeScreenshot("smoke-highway-collapsed-edge.png");

            // (c) Full World Map showing all 4 SE/SW/NE/NW extended highway spurs!
            spGame.worldMap.setOpen(true);
            spGame.draw();
            spGame.draw();
            TakeScreenshot("smoke-world-map-spurs.png");
            spGame.worldMap.setOpen(false);
        }
    }
    passed = passed && spursCountWalkOk && spursNoBldOverlapOk &&
             spursCollapsedEndsOk && spursPillarsOffRoadsOk;
    TraceLog(LOG_INFO,
             "corner-highway-spurs-smoke: walk=%d noBld=%d collapsed=%d pillarsOffRoads=%d",
             spursCountWalkOk, spursNoBldOverlapOk, spursCollapsedEndsOk,
             spursPillarsOffRoadsOk);

    // Broken Building Pathways (around non-road building sides & alleys) and
    // Large Piled-Up Wall Debris (20% of buildings, random 1st..3rd floor height) smoke test.
    bool wallDebris20PctOk = false;
    bool wallDebrisHeightRangeOk = false;
    bool brokenPathwaysOk = false;
    {
        Game bpGame(MatchConfig::survival());
        bpGame.smokeMode = true;
        int eligibleBlds = 0;
        int piledBlds = 0;
        bool hasFloor1Band = false;
        bool hasFloor2Band = false;
        bool hasFloor3Band = false;
        float tallestRubbleY = 0.0f;

        for (size_t i = 0; i < bpGame.cityLayout.buildings.size(); ++i) {
            const BuildingSpec& sp = bpGame.cityLayout.buildings[i];
            if (sp.isLandmark || sp.decay == BuildingDecay::TotalRuin) continue;
            ++eligibleBlds;
            if (sp.wallDebrisHeightFloors > 0.05f) {
                ++piledBlds;
                if (sp.wallDebrisHeightFloors >= 1.0f && sp.wallDebrisHeightFloors < 1.65f) {
                    hasFloor1Band = true;
                } else if (sp.wallDebrisHeightFloors >= 1.65f && sp.wallDebrisHeightFloors < 2.35f) {
                    hasFloor2Band = true;
                } else if (sp.wallDebrisHeightFloors >= 2.35f && sp.wallDebrisHeightFloors <= 3.01f) {
                    hasFloor3Band = true;
                }
                if (i < bpGame.buildings.size()) {
                    const Building& b = bpGame.buildings[i];
                    float maxRubbleTop = 0.0f;
                    for (const auto& p : b.pieces) {
                        if (p && p->type == PieceType::Rubble && p->floorIndex == -1) {
                            maxRubbleTop = std::max(maxRubbleTop, p->center.y + p->half.y);
                        }
                    }
                    if (maxRubbleTop > tallestRubbleY) {
                        tallestRubbleY = maxRubbleTop;
                    }
                }
            }
        }
        const float ratio =
            eligibleBlds > 0 ? static_cast<float>(piledBlds) / static_cast<float>(eligibleBlds)
                             : 0.0f;
        wallDebris20PctOk = eligibleBlds >= 50 && ratio >= 0.18f && ratio <= 0.22f;
        wallDebrisHeightRangeOk =
            hasFloor1Band && hasFloor2Band && hasFloor3Band && tallestRubbleY >= 7.5f;
        brokenPathwaysOk = bpGame.cityLayout.buildings.size() >= 50;

        // Helper: check that a camera vantage has clear air (no building footprint within pad).
        const auto cameraClearOfBuildings = [&](const Vector3& pt, float pad) -> bool {
            for (const BuildingSpec& ob : bpGame.cityLayout.buildings) {
                const float hx = 6.5f * (ob.footprintScaleX > 0.1f ? ob.footprintScaleX : 1.0f);
                const float hz = 6.5f * (ob.footprintScaleZ > 0.1f ? ob.footprintScaleZ : 1.0f);
                const float r = std::hypot(hx, hz) + pad;
                if (std::hypot(pt.x - ob.position.x, pt.z - ob.position.z) < r) return false;
            }
            return true;
        };

        // Pick a tall 2nd/3rd-floor wall debris pile whose outward vantage is unobstructed!
        Vector3 debrisCamPos{};
        Vector3 debrisCamTgt{};
        Vector3 debrisLightPos{};
        bool haveDebrisCam = false;
        for (size_t i = 0; i < bpGame.cityLayout.buildings.size() && i < bpGame.buildings.size(); ++i) {
            const BuildingSpec& sp = bpGame.cityLayout.buildings[i];
            if (sp.isLandmark || sp.decay == BuildingDecay::TotalRuin) continue;
            if (sp.wallDebrisHeightFloors < 2.2f || sp.noLights) continue;
            if (std::fabs(sp.position.x) > 460.0f || std::fabs(sp.position.z) > 460.0f) continue;
            const Building& b = bpGame.buildings[i];
            Vector3 pileSum{};
            int pileN = 0;
            for (const auto& p : b.pieces) {
                if (p && p->type == PieceType::Rubble && p->floorIndex == -1) {
                    pileSum = Vector3Add(pileSum, p->center);
                    ++pileN;
                }
            }
            if (pileN == 0) continue;
            const Vector3 pileC = Vector3Scale(pileSum, 1.0f / static_cast<float>(pileN));
            Vector3 outDir = Vector3Subtract(pileC, b.origin);
            outDir.y = 0.0f;
            const float outLen = Vector3Length(outDir);
            if (outLen < 0.5f) continue;
            outDir = Vector3Scale(outDir, 1.0f / outLen);
            const Vector3 sideDir{-outDir.z, 0.0f, outDir.x};
            for (float sideSign : {1.0f, -1.0f, 0.0f}) {
                const Vector3 camPos = Vector3Add(
                    pileC, Vector3Add(Vector3Scale(outDir, 22.0f),
                                      Vector3Add(Vector3Scale(sideDir, 10.0f * sideSign),
                                                 Vector3{0.0f, 8.5f, 0.0f})));
                const Vector3 midPt = Vector3Scale(Vector3Add(camPos, pileC), 0.5f);
                if (cameraClearOfBuildings(camPos, 3.0f) && cameraClearOfBuildings(midPt, 1.5f)) {
                    debrisCamPos = camPos;
                    debrisCamTgt = Vector3{pileC.x, 4.8f, pileC.z};
                    debrisLightPos = Vector3Add(
                        pileC, Vector3Add(Vector3Scale(outDir, 11.0f), Vector3{0.0f, 11.5f, 0.0f}));
                    haveDebrisCam = true;
                    break;
                }
            }
            if (haveDebrisCam) break;
        }
        if (haveDebrisCam) {
            bpGame.cameraController.firstPerson = false;
            bpGame.camera.position = debrisCamPos;
            bpGame.camera.target = debrisCamTgt;
            bpGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            bpGame.camera.fovy = 58.0f;
            bpGame.lighting.registerPointLight(
                debrisLightPos, Vector3{1.0f, 0.90f, 0.76f}, 24.0f, 110.0f, false, 0, false);
            bpGame.lighting.update(kSmokeDelta);
            bpGame.draw();
            bpGame.draw();
            TakeScreenshot("smoke-building-wall-debris.png");
        }

        // Pick a pair of neighboring general buildings separated by an open sandy alley
        // (no road in between) and frame the broken concrete pathways from clear open air!
        Vector3 pathCamPos{};
        Vector3 pathCamTgt{};
        Vector3 pathLightPos{};
        bool havePathCam = false;
        for (size_t i = 0; i < bpGame.cityLayout.buildings.size() && !havePathCam; ++i) {
            const BuildingSpec& a = bpGame.cityLayout.buildings[i];
            if (a.isLandmark || a.decay == BuildingDecay::TotalRuin || a.noLights) continue;
            if (std::fabs(a.position.x) > 420.0f || std::fabs(a.position.z) > 420.0f) continue;
            for (size_t j = i + 1; j < bpGame.cityLayout.buildings.size(); ++j) {
                const BuildingSpec& b = bpGame.cityLayout.buildings[j];
                if (b.isLandmark || b.decay == BuildingDecay::TotalRuin) continue;
                const float dx = b.position.x - a.position.x;
                const float dz = b.position.z - a.position.z;
                const float d = std::hypot(dx, dz);
                if (d < 22.0f || d > 36.0f) continue;
                const Vector3 mid{(a.position.x + b.position.x) * 0.5f, 0.0f,
                                  (a.position.z + b.position.z) * 0.5f};
                // Skip if a road runs through the midpoint.
                bool onRoad = false;
                for (const CityRoad& rd : bpGame.cityLayout.roads) {
                    if (geom::pointNearObbXz(mid, 5.0f, rd.center, rd.half, rd.yaw)) {
                        onRoad = true;
                        break;
                    }
                }
                if (onRoad) continue;
                const Vector3 perp{-dz / d, 0.0f, dx / d};
                for (float s : {1.0f, -1.0f}) {
                    const Vector3 cam = Vector3{mid.x + perp.x * 16.0f * s, 9.5f,
                                                mid.z + perp.z * 16.0f * s};
                    if (cameraClearOfBuildings(cam, 3.0f)) {
                        pathCamPos = cam;
                        pathCamTgt = Vector3{mid.x, 0.8f, mid.z};
                        pathLightPos = Vector3{mid.x + perp.x * 6.0f * s, 11.0f,
                                               mid.z + perp.z * 6.0f * s};
                        havePathCam = true;
                        break;
                    }
                }
                if (havePathCam) break;
            }
        }
        if (havePathCam) {
            bpGame.cameraController.firstPerson = false;
            bpGame.camera.position = pathCamPos;
            bpGame.camera.target = pathCamTgt;
            bpGame.camera.up = Vector3{0.0f, 1.0f, 0.0f};
            bpGame.camera.fovy = 62.0f;
            bpGame.lighting.registerPointLight(
                pathLightPos, Vector3{0.96f, 0.94f, 0.88f}, 24.0f, 100.0f, false, 0, false);
            bpGame.lighting.update(kSmokeDelta);
            bpGame.draw();
            bpGame.draw();
            TakeScreenshot("smoke-broken-building-pathways.png");
        }
    }
    passed = passed && wallDebris20PctOk && wallDebrisHeightRangeOk && brokenPathwaysOk;
    TraceLog(LOG_INFO,
             "broken-paths-wall-debris-smoke: pct20=%d heights=%d pathways=%d",
             wallDebris20PctOk, wallDebrisHeightRangeOk, brokenPathwaysOk);

    // --- Sleek Compact Detailed Robot Heads (+30% Head HP, tighter hitbox, detailed visors) ---
    bool headHp30PctOk = false;
    bool headSleekHitboxOk = false;
    {
        const RobotBuild sr1 = scoutSR1Build();
        const RobotBuild sr2 = standardBuild();
        const RobotBuild med = heavyBuild();
        const RobotBuild lrg = largeBuild();
        const RobotBuild tit = titanBuild();
        const ItemDef& hd1 = Inventory::itemDef(ItemId::PartHead);
        const ItemDef& hd2 = Inventory::itemDef(ItemId::PartHeadT2);
        headHp30PctOk =
            std::fabs(sr1.headHealth - 68.25f) < 1e-3f &&
            std::fabs(sr2.headHealth - 97.5f) < 1e-3f &&
            std::fabs(med.headHealth - 126.75f) < 1e-3f &&
            std::fabs(lrg.headHealth - 195.0f) < 1e-3f &&
            std::fabs(tit.headHealth - 390.0f) < 1e-3f &&
            std::fabs(hd1.weaponDamage - 97.5f) < 1e-3f &&
            std::fabs(hd2.weaponDamage - 126.75f) < 1e-3f;

        // Verify dead-center headshot hits RobotPart::Head while grazing shots at
        // the old wider/taller head edge miss the tighter sleek head hitbox.
        RobotRig testRig(sr2);
        testRig.position = Vector3{0.0f, 0.0f, 0.0f};
        testRig.yaw = 0.0f;
        testRig.pelvisYaw = 0.0f;
        const Vector3 hc = testRig.headCenterWorld();
        RobotPart centerHit = RobotPart::None;
        const float tCenter = testRig.rayHit(
            Ray{Vector3{hc.x, hc.y, hc.z + 20.0f}, Vector3{0.0f, 0.0f, -1.0f}},
            40.0f, &centerHit);
        RobotPart oldEdgeHit = RobotPart::None;
        // Old SR2 head half-width was 0.48 * 0.5 * 2.13 = 0.5112u; new half-width is
        // 0.38 * 0.46 * 2.13 = 0.3723u -> ray at dx = 0.44u would hit old head but misses new!
        const float tOldEdge = testRig.rayHit(
            Ray{Vector3{hc.x + 0.44f, hc.y, hc.z + 20.0f}, Vector3{0.0f, 0.0f, -1.0f}},
            40.0f, &oldEdgeHit);
        headSleekHitboxOk =
            tCenter >= 0.0f && centerHit == RobotPart::Head &&
            (tOldEdge < 0.0f || oldEdgeHit != RobotPart::Head) &&
            sr2.headWidth < 0.85f && sr1.headWidth < sr2.headWidth;

        // Close-up showcase screenshot of all 5 sleek detailed heads & visors (SR1, SR2, Med, Large, Titan).
        {
            LightingSystem hLight;
            hLight.init();
            const Shader& sh = hLight.getShader();
            const Texture2D& rTex = hLight.robotMetalTexture();
            const Texture2D& rNorm = hLight.robotMetalNormalTexture();
            const Texture2D& wTex = hLight.weaponMetalTexture();
            const Texture2D& wNorm = hLight.weaponMetalNormalTexture();

            // Render a 5-column close-up portrait grid (SR1, SR2, Medium, Large, Titan)
            // using each class's exact scaled distance so every head fills its frame cleanly!
            const RobotClass classes[5] = {
                RobotClass::ScoutSR1, RobotClass::Standard, RobotClass::Heavy,
                RobotClass::Large,    RobotClass::Titan,
            };
            const Color visors[5] = {
                Color{255, 190, 56, 255},
                Color{70, 210, 255, 255},
                Color{255, 92, 52, 255},
                Color{255, 62, 52, 255},
                Color{255, 42, 42, 255},
            };
            const char* labels[5] = {"SR1", "SR2", "MEDIUM", "LARGE", "TITAN"};
            const int scrW = GetScreenWidth();
            const int scrH = GetScreenHeight();
            const int colW = scrW / 5;
            hLight.registerPointLight(Vector3{3.5f, 8.5f, 7.0f}, Vector3{1.0f, 0.95f, 0.90f},
                                      32.0f, 80.0f, false, 0, false);
            hLight.registerPointLight(Vector3{-4.5f, 7.5f, 6.0f}, Vector3{0.78f, 0.88f, 1.0f},
                                      26.0f, 75.0f, false, 0, false);
            hLight.update(kSmokeDelta);

            RenderTexture2D colRt = LoadRenderTexture(colW, scrH);
            // Pre-render each robot class portrait into its own exact-aspect texture,
            // then composite all 5 columns cleanly into the showcase screenshot.
            RenderTexture2D cols[5]{};
            for (int i = 0; i < 5; ++i) {
                cols[i] = (i == 0) ? colRt : LoadRenderTexture(colW, scrH);
                RobotRig rig(buildForClass(classes[i]));
                rig.setShader(sh);
                rig.setMetalTexture(rTex, &rNorm);
                rig.setWeaponTexture(wTex, &wNorm);
                rig.setVisorColor(visors[i]);
                rig.yaw = -0.26f;
                rig.pelvisYaw = rig.yaw;
                rig.position = Vector3{0.0f, 6.0f - rig.build().headY, 0.0f};
                const float hScale = std::max(rig.build().headWidth, rig.build().headHeight);
                Camera3D cam{};
                cam.position = Vector3{0.0f, 6.0f + hScale * 0.22f, hScale * 3.85f};
                cam.target = Vector3{0.0f, 6.0f - hScale * 0.10f, 0.0f};
                cam.up = Vector3{0.0f, 1.0f, 0.0f};
                cam.fovy = 38.0f;
                cam.projection = CAMERA_PERSPECTIVE;
                BeginTextureMode(cols[i]);
                ClearBackground(Color{16, 20, 28, 255});
                BeginMode3D(cam);
                hLight.beginLighting(cam, nullptr, colW, scrH);
                hLight.endWorldPass();
                rig.draw(RigLod::Full);
                hLight.endLighting();
                EndMode3D();
                EndTextureMode();
            }
            for (int f = 0; f < 2; ++f) {
                BeginDrawing();
                ClearBackground(Color{16, 20, 28, 255});
                for (int i = 0; i < 5; ++i) {
                    const Rectangle src{0.0f, 0.0f, static_cast<float>(colW),
                                        -static_cast<float>(scrH)};
                    const Rectangle dst{static_cast<float>(i * colW), 0.0f,
                                        static_cast<float>(colW), static_cast<float>(scrH)};
                    DrawTexturePro(cols[i].texture, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
                    if (i > 0) DrawLine(i * colW, 48, i * colW, scrH, Color{70, 95, 125, 160});
                    DrawText(labels[i], i * colW + 14, scrH - 34, 22, Color{225, 240, 255, 245});
                }
                DrawText("Sleek Detailed Robot Heads & Visors (+30% Head HP)",
                         18, 14, 22, Color{220, 238, 255, 245});
                EndDrawing();
            }
            TakeScreenshot("smoke-sleek-robot-heads.png");
            for (int i = 0; i < 5; ++i) UnloadRenderTexture(cols[i]);
        }
    }
    passed = passed && headHp30PctOk && headSleekHitboxOk;
    TraceLog(LOG_INFO, "sleek-robot-heads-smoke: hp30=%d sleekHitbox=%d",
             headHp30PctOk, headSleekHitboxOk);

    // --- Player Screen-Edge Weapon-Hit Glow (green on shield hit, red on body hit) ---
    bool edgeGlowShieldOk = false;
    bool edgeGlowBodySwitchOk = false;
    bool edgeGlowNonWeaponAndDecayOk = false;
    {
        Game gGlow(MatchConfig::duel());
        gGlow.smokeMode = true;
        gGlow.cameraController.firstPerson = true;
        gGlow.cameraController.syncTransformAndAim();

        // 1. Non-weapon collapse hit must NOT trigger the weapon-hit edge glow.
        gGlow.damageSystem.applyDamage(gGlow.player, 15.0f, gGlow.player.position,
                                       RobotPart::None, /*isWeaponFire=*/false);
        gGlow.updateHud();
        const bool collapseQuiet =
            gGlow.player.shieldEdgeGlow() <= 1e-4f && gGlow.player.bodyEdgeGlow() <= 1e-4f &&
            gGlow.hud.hitEdgeGlowShield() <= 1e-4f && gGlow.hud.hitEdgeGlowBody() <= 1e-4f;

        // 2. Weapons fire hitting active shields -> green translucent edge glow!
        gGlow.damageSystem.applyDamage(gGlow.player, 24.0f, gGlow.player.position,
                                       RobotPart::Torso, /*isWeaponFire=*/true);
        gGlow.updateHud();
        edgeGlowShieldOk =
            gGlow.player.shield > 0.0f &&
            gGlow.hud.hitEdgeGlowShield() >= 0.70f &&
            gGlow.hud.hitEdgeGlowBody() <= 1e-4f;
        gGlow.lighting.update(kSmokeDelta);
        gGlow.draw();
        gGlow.draw();
        TakeScreenshot("smoke-shield-hit-glow.png");

        // 3. Shields drop to 0 and weapons fire hits the robot body -> switches to RED glow!
        gGlow.player.shield = 0.0f;
        gGlow.damageSystem.applyDamage(gGlow.player, 28.0f, gGlow.player.position,
                                       RobotPart::Torso, /*isWeaponFire=*/true);
        gGlow.updateHud();
        edgeGlowBodySwitchOk =
            gGlow.hud.hitEdgeGlowBody() >= 0.75f &&
            gGlow.hud.hitEdgeGlowShield() <= 1e-4f;
        gGlow.lighting.update(kSmokeDelta);
        gGlow.draw();
        gGlow.draw();
        TakeScreenshot("smoke-body-hit-glow.png");

        // 4. Glow decays cleanly back to zero over ~0.8s without further weapon hits.
        const Vector3 aimAhead = Vector3Add(gGlow.player.position, Vector3{0.0f, 3.0f, 40.0f});
        for (int f = 0; f < 55; ++f) {
            gGlow.player.update(kSmokeDelta, gGlow.input, gGlow.player.yaw, aimAhead);
        }
        gGlow.updateHud();
        edgeGlowNonWeaponAndDecayOk =
            collapseQuiet &&
            gGlow.hud.hitEdgeGlowShield() <= 1e-4f &&
            gGlow.hud.hitEdgeGlowBody() <= 1e-4f;
    }
    passed = passed && edgeGlowShieldOk && edgeGlowBodySwitchOk && edgeGlowNonWeaponAndDecayOk;
    TraceLog(LOG_INFO, "player-hit-edge-glow-smoke: shield=%d bodySwitch=%d nonWeaponDecay=%d",
             edgeGlowShieldOk, edgeGlowBodySwitchOk, edgeGlowNonWeaponAndDecayOk);

    // --- Enemy SR1 restrained AI dash frequency check ---
    bool sr1RestrainedDashOk = false;
    {
        Arena dArena(400.0f);
        std::vector<Building> dEmpty;
        TacticalMap dMap;
        dMap.configure(&dArena, &dEmpty);
        dMap.refreshIfNeeded(1);
        Damageable sr1Dummy{}, sr2Dummy{}, playerDummy{};

        AiTactics sr1Tactics, sr2Tactics;
        sr1Tactics.setMap(&dMap);
        sr2Tactics.setMap(&dMap);

        AiSelfSnapshot sr1Self{};
        sr1Self.position = Vector3{0.0f, 0.0f, 20.0f};
        sr1Self.health = sr1Self.maxHealth = 175.0f;
        sr1Self.shield = sr1Self.maxShield = 140.0f;
        sr1Self.teamId = kEnemyTeam;
        sr1Self.entity = &sr1Dummy;
        sr1Self.dashFuel = 1.30f;
        sr1Self.robotClass = RobotClass::ScoutSR1;

        AiSelfSnapshot sr2Self = sr1Self;
        sr2Self.entity = &sr2Dummy;
        sr2Self.dashFuel = 1.0f;
        sr2Self.robotClass = RobotClass::Standard;

        AiTargetSnapshot pSnap{};
        pSnap.entity = &playerDummy;
        pSnap.position = Vector3{0.0f, 0.0f, 0.0f};
        pSnap.aimDirection = Vector3{0.0f, 0.0f, 1.0f};  // aiming directly at bot at 20u
        pSnap.health = pSnap.maxHealth = 250.0f;
        pSnap.teamId = kPlayerTeam;
        pSnap.isPlayer = true;
        std::vector<AiTargetSnapshot> tgts{pSnap};

        // At 20u (mid-close range): enemy SR2 dodge-dashes when aimed at, whereas
        // enemy SR1 does NOT spam dodge-dashes at 20u!
        const AiIntent sr1Mid = sr1Tactics.update(0.1f, sr1Self, tgts);
        const AiIntent sr2Mid = sr2Tactics.update(0.1f, sr2Self, tgts);

        // Even at point-blank (10u), after one dodge-dash enemy SR1 must NOT
        // immediately dash again 3s later (9.5s cooldown holds it back).
        AiTactics sr1CloseTactics;
        sr1CloseTactics.setMap(&dMap);
        sr1Self.position = Vector3{0.0f, 0.0f, 10.0f};
        const AiIntent sr1Close1 = sr1CloseTactics.update(0.1f, sr1Self, tgts);
        sr1Self.dashFuel = 1.0f;
        bool sr1SecondDashWithin5s = false;
        for (int i = 0; i < 50; ++i) {
            const AiIntent step = sr1CloseTactics.update(0.1f, sr1Self, tgts);
            if (step.dash) sr1SecondDashWithin5s = true;
        }
        sr1RestrainedDashOk = !sr1Mid.dash && sr2Mid.dash &&
                              sr1Close1.dash && !sr1SecondDashWithin5s;
    }
    passed = passed && sr1RestrainedDashOk;
    TraceLog(LOG_INFO, "sr1-restrained-dash-smoke: ok=%d", sr1RestrainedDashOk);

    passed = passed && hiddenFaceCullOk && facadeTrimOk && visualDecorOk &&
             instancedPropsOk && midLodOk && chunkDetachOk;
    TraceLog(LOG_INFO,
             "detail-chunk-smoke: hiddenFace=%d facadeTrim=%d decor=%d instanced=%d midLod=%d chunks=%d",
             hiddenFaceCullOk, facadeTrimOk, visualDecorOk, instancedPropsOk,
             midLodOk, chunkDetachOk);
    return passed;
}

