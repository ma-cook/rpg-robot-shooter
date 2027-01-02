#include "player/PlayerRobot.hpp"

#include "core/Input.hpp"
#include "rpg/SkillSystem.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/DebrisSystem.hpp"
#include "world/Highway.hpp"

namespace {
/** Per-frame horizontal displacement below this counts as standing still. */
constexpr float kWalkMoveEpsilon = 1.0e-4f;
/** How quickly the arm stance blends between hip-fire and raised aim. */
constexpr float kRaiseBlendRate = 12.0f;
/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
/** Chunks spawned when an arm shatters. */
constexpr int kArmDebrisCount = 8;
constexpr float kArmDebrisSize = 0.55f;
}  // namespace

PlayerRobot::PlayerRobot(DamageSystem& damageSystem, const Arena* arena,
                         DebrisSystem* debris, RobotClass robotClass)
    : arena_(arena), debris_(debris), damageSystem_(damageSystem),
      rig(buildForClass(robotClass)) {
    const RobotBuild& profile = rig.build();
    const bool isScout = robotClass == RobotClass::ScoutSR1;
    const bool isSr3 = robotClass == RobotClass::SmallSR3;
    if (isScout) {
        // Player SR1: deep glossy dark obsidian-slate finish with vivid cyan accent
        // and a left-shoulder mounted rocket pod.
        rig.setColors(0x1c2530u, 0x38b6ffu);
        rig.setShoulderRockets(/*rightSide=*/false, /*leftSide=*/true);
    } else if (isSr3) {
        // Player SR3: heavy dark olive-titanium plating with siege amber-crimson trim
        // and shoulder-mounted homing missile launchers on BOTH shoulders.
        rig.setColors(profile.colors.body, profile.colors.accent);
        rig.setShoulderRockets(/*rightSide=*/false, /*leftSide=*/false);
        rig.setShoulderMissiles(/*rightSide=*/true, /*leftSide=*/true);
    } else {
        rig.setShoulderRockets(/*rightSide=*/true, /*leftSide=*/false);
    }
    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = yaw;
    health = maxHealth = profile.torsoHealth;
    shield = maxShield = profile.shield;
    energy = maxEnergy = profile.maxEnergy;
    energyRegenRate = profile.energyRegen;
    maxJumpjetFuel_ = jumpjetFuel_ = profile.maxJumpjetFuel;
    maxDashFuel_ = dashFuel_ = profile.maxDashFuel;
    dashPart_ = profile.dashPart;

    // Sectional health from the chosen chassis profile (SR1 = -30% HP/shield, SR2 = baseline).
    parts[static_cast<int>(RobotPart::Torso)] = {profile.torsoHealth, profile.torsoHealth, false};
    parts[static_cast<int>(RobotPart::Head)] = {profile.headHealth, profile.headHealth, false};
    for (const RobotPart part : {RobotPart::ArmL, RobotPart::ArmR}) {
        parts[static_cast<int>(part)] = {profile.armHealth, profile.armHealth, false};
    }
    for (const RobotPart part : {RobotPart::LegL, RobotPart::LegR}) {
        parts[static_cast<int>(part)] = {profile.legHealth, profile.legHealth, false};
    }

    damageSystem.registerEntity(*this);
}

void PlayerRobot::update(float dt, const InputManager& input, float aimYaw,
                         const Vector3& aimPoint) {
    if (dt <= 0.0f) return;

    // 1. Aiming: the torso follows aimYaw with smooth mech-servo inertia
    //    (tight in first-person, up to +/-48 deg in third-person) while the
    //    arms independently snap & track directly onto the exact 3D aimPoint
    //    within realistic shoulder ROM. Movement & dash use `aimYaw` directly
    //    so WASD/stick controls stay 100% instant and crisp.
    {
        float yawErr = std::atan2(std::sin(aimYaw - yaw), std::cos(aimYaw - yaw));
        const float maxTorsoLag = rig.hideFace ? 0.14f : 0.84f;
        if (std::fabs(yawErr) > maxTorsoLag) {
            yaw = aimYaw - std::copysign(maxTorsoLag, yawErr);
            yawErr = std::copysign(maxTorsoLag, yawErr);
        }
        const float torsoTurnRate =
            rig.hideFace ? 26.0f : (input.raiseArms() ? 11.5f : 7.8f);
        yaw += yawErr * (1.0f - std::exp(-torsoTurnRate * dt));
        yaw = std::atan2(std::sin(yaw), std::cos(yaw));
    }

    // 2. Hold-to-dash input: holding Ctrl / Xbox RB + a movement direction
    //    ignites a dash (grounded or airborne) governed by the equipped Dash
    //    Part's speed, max distance, and dash energy cost. Releasing Ctrl / RB
    //    stops the dash immediately; holding it carries the robot until max
    //    distance (spending dash energy proportionally). Even when both legs
    //    are destroyed, emergency thrusters still allow dashing at half speed.
    if (dashing_ && (!input.dashHeld() || !canDash())) {
        dashing_ = false;
        dashDistTraveled_ = 0.0f;
        dashEnergySpent_ = 0.0f;
        dashRegenTimer_ =
            ((maxDashFuel_ - dashFuel_) / std::max(0.01f, maxDashFuel_)) * kDashCooldown;
    }
    if (input.dashPressed() && !dashing_ && !isStumbling() && canDash() &&
        dashFuel_ + 1e-4f >= dashPart_.energyCost) {
        const float mx = input.moveX();
        const float mz = input.moveZ();
        if (mx != 0.0f || mz != 0.0f) {
            const float len = std::sqrt(mx * mx + mz * mz);
            const float sinY = std::sin(aimYaw);
            const float cosY = std::cos(aimYaw);
            // forward = (sin, 0, cos); right = forward x up = (-cos, 0, sin)
            dashDir_ = Vector3{(sinY * mz - cosY * mx) / len, 0.0f,
                               (cosY * mz + sinY * mx) / len};
            dashing_ = true;
        turningAround_ = false;
            dashDistTraveled_ = 0.0f;
            dashEnergySpent_ = 0.0f;
        }
    }

    // 3. Jump & Jumpjet input:
    //    - Grounded: Space or Xbox A launches a jump.
    //    - Airborne: Space or Xbox L3 activates jump jets (L3 supports both
    //      click-and-hold and quick-click toggle; clicking again cuts jets).
    if (!dashing_) {
        if (grounded_) {
            if (input.jumpPressed()) {
                tryJump();
            }
        } else if (input.jumpjetPressed()) {
            if (jumpjetActive_) {
                jumpjetActive_ = false;
            } else {
                tryActivateJumpjet();
            }
        }
        if (jumpjetActive_ &&
            (!input.jumpjetHeld() || jumpjetFuel_ <= 0.0f || !canActivateJumpjet())) {
            jumpjetActive_ = false;
        }
    }

    // 4. Movement relative to yaw (WASD or Xbox Left Stick analog vector).
    const float moveX = input.moveX();
    const float moveZ = input.moveZ();
    const bool moving = moveX != 0.0f || moveZ != 0.0f;

    const float prevX = position.x;
    const float prevZ = position.z;
    float moveYaw = rig.pelvisYaw;
    float pelvisTarget = rig.pelvisYaw;
    float pelvisTurnStep = 0.0f;
    float intendedSpeed = 0.0f;
    bool walkingBackward = false;
    const bool stumblingNow = stumbleTimer_ > 0.0f;
    if (stumblingNow) {
        stumbleTimer_ = std::max(0.0f, stumbleTimer_ - dt);
        dashing_ = false;
        turningAround_ = false;
        position.x += stumbleVel_.x * dt;
        position.z += stumbleVel_.z * dt;
        const float damp = std::exp(-4.0f * dt);
        stumbleVel_.x *= damp;
        stumbleVel_.z *= damp;
        intendedSpeed = std::hypot(stumbleVel_.x, stumbleVel_.z);
        const float u = 1.0f - (stumbleTimer_ / std::max(0.05f, stumbleDuration_));
        const float env = std::sin(PI * std::pow(std::clamp(u, 0.0f, 1.0f), 0.65f));
        rig.stumblePitch = stumbleLocalPitch_ * env;
        rig.stumbleRoll = stumbleLocalRoll_ * env;
        if (stumbleTimer_ <= 0.0f) {
            stumbleVel_ = Vector3{};
            rig.stumblePitch = 0.0f;
            rig.stumbleRoll = 0.0f;
        }
    } else if (std::fabs(rig.stumblePitch) > 1e-4f || std::fabs(rig.stumbleRoll) > 1e-4f) {
        const float decay = std::exp(-14.0f * dt);
        rig.stumblePitch *= decay;
        rig.stumbleRoll *= decay;
    }

    if (stumblingNow) {
        // Voluntary locomotion suppressed while staggering from a dash impact.
    } else if (dashing_) {
        // Dash movement governed by equipped Dash Part (speed, max distance,
        // energy cost; Leg Circuits scales it; one or both destroyed legs dash
        // at half speed), bypassing crouch/aim walk modifiers.
        const float effDashSpeed =
            dashPart_.speedUnitsPerSec * moveSpeedMultiplier() * dashSpeedScale();
        const float effMaxDist =
            dashPart_.maxDistanceUnits * moveSpeedMultiplier() * dashSpeedScale();
        const float remainingDist = std::max(0.0f, effMaxDist - dashDistTraveled_);
        const float stepDist = std::min(effDashSpeed * dt, remainingDist);
        position.x += dashDir_.x * stepDist;
        position.z += dashDir_.z * stepDist;
        dashDistTraveled_ += stepDist;
        const float distFrac = (effMaxDist > 1e-4f) ? (stepDist / effMaxDist) : 1.0f;
        const float fuelDelta = std::min(
            dashFuel_,
            std::min(std::max(0.0f, dashPart_.energyCost - dashEnergySpent_),
                     dashPart_.energyCost * distFrac));
        dashFuel_ = std::max(0.0f, dashFuel_ - fuelDelta);
        dashEnergySpent_ += fuelDelta;
        intendedSpeed = effDashSpeed;
        moveYaw = std::atan2(dashDir_.x, dashDir_.z);
        pelvisTarget = moveYaw;
        float dyaw = pelvisTarget - rig.pelvisYaw;
        dyaw = std::atan2(std::sin(dyaw), std::cos(dyaw));
        rig.pelvisYaw += dyaw * (1.0f - std::exp(-kPelvisTurnRate * dt));
    } else if (moving) {
        const float len = std::sqrt(moveX * moveX + moveZ * moveZ);
        const float throttle = std::min(1.0f, len);
        const float sinY = std::sin(aimYaw);
        const float cosY = std::cos(aimYaw);
        // forward = (sin, 0, cos); right = forward x up = (-cos, 0, sin)
        const float dirX = (sinY * moveZ - cosY * moveX) / len;
        const float dirZ = (cosY * moveZ + sinY * moveX) / len;
        moveYaw = std::atan2(dirX, dirZ);

        // Walking backwards (S / stick back): legs face forward (reverse stride)
        // at half forward walking speed. For diagonal back-left / back-right
        // (S+A / S+D), keep whichever pelvis orientation is closer to the legs'
        // current facing so holding A/D and pressing S (or holding S and pressing
        // A/D) curves smoothly without triggering a 180-deg pivot stop.
        const float revYaw = std::atan2(std::sin(moveYaw + PI), std::cos(moveYaw + PI));
        if (moveZ < -0.15f && std::fabs(moveX) < 0.25f) {
            walkingBackward = true;
        } else if (moveZ < -0.15f && std::fabs(moveZ) >= std::fabs(moveX) * 0.75f) {
            walkingBackward = robotMove::absYawDiff(revYaw, rig.pelvisYaw) <=
                              robotMove::absYawDiff(moveYaw, rig.pelvisYaw);
        }
        if (input.raiseArms()) {
            pelvisTarget = aimYaw;
        } else if (walkingBackward) {
            pelvisTarget = revYaw;
        } else {
            pelvisTarget = moveYaw;
        }

        const float prevPelvisYaw = rig.pelvisYaw;
        rig.pelvisYaw = robotMove::stepPelvisYaw(rig.pelvisYaw, pelvisTarget, dt, &pelvisTurnStep);

        const bool crouchWalking = input.crouchHeld() && grounded_;
        float speed = rig.build().speed * moveSpeedMultiplier() * speedScale() * throttle;
        if (walkingBackward) {
            speed *= robotMove::kBackwardWalkSpeedScale;
        }
        if (crouchWalking) {
            speed *= kCrouchSpeedScale;
        } else if (input.raiseArms()) {
            speed *= kAimWalkSpeedScale;
        }
        // Smooth W/S <-> A/D transitions keep moving while legs turn; only
        // near-opposite reversals (e.g. Right <-> Left, >= ~125 deg) hold in
        // place to pivot the legs around before walking off.
        if (grounded_ && !input.raiseArms()) {
            speed *= robotMove::updateTurnaroundWalkScale(
                turningAround_, prevPelvisYaw, rig.pelvisYaw, pelvisTarget);
        } else {
            turningAround_ = false;
        }
        position.x += dirX * speed * dt;
        position.z += dirZ * speed * dt;
        intendedSpeed = speed;
    } else if (input.raiseArms()) {
        turningAround_ = false;
        pelvisTarget = aimYaw;
        rig.pelvisYaw = robotMove::stepPelvisYaw(rig.pelvisYaw, pelvisTarget, dt, &pelvisTurnStep);
    } else {
        turningAround_ = false;
    }

    // Ground-height gate: ramp sides and deck rails wall off moves that would
    // need to climb more than kMaxStepUp; retrying the axes separately keeps
    // the robot sliding along the wall instead of stopping dead.
    if ((stumblingNow || dashing_ || moving) && (highway_ != nullptr || arena_ != nullptr)) {
        const auto walled = [&](float x, float z) {
            bool blocked = false;
            if (highway_ != nullptr) {
                (void)highway_->groundHeight(Vector3{x, position.y, z}, position.y,
                                             kMaxStepUp, &blocked);
                if (blocked) return true;
            }
            if (arena_ != nullptr) {
                (void)arena_->basementGroundHeight(Vector3{x, position.y, z}, position.y,
                                                   kMaxStepUp, &blocked);
                if (blocked) return true;
            }
            return false;
        };
        if (walled(position.x, position.z)) {
            const float newX = position.x;
            const float newZ = position.z;
            if (!walled(newX, prevZ)) {
                position.z = prevZ;  // slide along the wall (keep x)
            } else if (!walled(prevX, newZ)) {
                position.x = prevX;  // slide along the wall (keep z)
            } else {
                position.x = prevX;  // fully walled: no move this frame
                position.z = prevZ;
            }
        }
    }

    if (dashing_) {
        const float effMaxDist =
            dashPart_.maxDistanceUnits * speedBonusScale_ * dashSpeedScale();
        if (dashDistTraveled_ >= effMaxDist - 1e-4f || dashFuel_ <= 1e-5f) {
            dashing_ = false;
            dashDistTraveled_ = 0.0f;
            dashEnergySpent_ = 0.0f;
            // Refill resumes as soon as the dash ends proportional to fuel spent.
            dashRegenTimer_ =
                ((maxDashFuel_ - dashFuel_) / std::max(0.01f, maxDashFuel_)) * kDashCooldown;
        }
    }

    // Pelvis rotation is already integrated above prior to grounded walk
    // alignment gating so legs turn at 180 deg / 1.5s before striding off.

    // 5. Fuel + vertical physics + horizontal collision. Walking into a
    //    standing building piece grinds it: damage per second scales with the
    //    intended movement speed. A dash obliterates the piece on the first
    //    contact frame (death listeners spawn debris and feed the collapse
    //    trigger; the robot plows through the rubble next frame).
    updateJumpjetFuel(dt);
    updateDashFuel(dt);
    updateVerticalMotion(dt);
    if (arena_) {
        arena_->shatterFragileAt(position, rig.build().radius, rig.build().topHeight,
                                 damageSystem_);
        if (BuildingPiece* contacted =
                arena_->collide(position, rig.build().radius, rig.build().topHeight);
            contacted != nullptr && intendedSpeed > 0.0f) {
            if (dashing_) {
                damageSystem_.applyDamage(*contacted, 1.0e6f, position);
            } else {
                damageSystem_.applyDamage(*contacted,
                                          intendedSpeed * kRamDamagePerSpeedSecond * dt,
                                          position);
            }
        }
    }

    // 6. Sync the rig to the simulated state and advance jump animation.
    //    Crouch is a grounded stance: it switches off as soon as the robot is
    //    airborne and resumes on landing if C is still held. The dash stance
    //    suppresses it entirely (and Space jumps) for the dash duration.
    crouched_ = input.crouchHeld() && grounded_ && !dashing_;
    rig.position = position;
    rig.yaw = yaw;
    rig.setJumpAirborne(!grounded_);
    rig.setJumpjetActive(jumpjetActive_);
    rig.setCrouched(crouched_);
    rig.setDashing(dashing_);
    rig.updateJumpAnimation(dt);

    // 7. Animate: arms point at the aim point (hip level by default, raised
    //    while Shift is held); legs swing while walking, then the active
    //    jump/jet offsets layer on top. While dashing the walk cycle freezes
    //    and the legs hand over to the dash lunge blend.
    const float targetRaise = input.raiseArms() ? 1.0f : 0.0f;
    raiseBlend_ += (targetRaise - raiseBlend_) * (1.0f - std::exp(-kRaiseBlendRate * dt));
    syncAimPitch(aimPoint);

    const float actualDx = position.x - prevX;
    const float actualDz = position.z - prevZ;
    const float distXZ = std::sqrt(actualDx * actualDx + actualDz * actualDz);
    actualSpeedUnitsPerSec_ = (dt > 1e-5f) ? (distXZ / dt) : 0.0f;
    const float speedBlend = 1.0f - std::exp(-14.0f * dt);
    displaySpeedUnitsPerSec_ += (actualSpeedUnitsPerSec_ - displaySpeedUnitsPerSec_) * speedBlend;
    if (actualSpeedUnitsPerSec_ < 0.01f && displaySpeedUnitsPerSec_ < 0.08f) {
        displaySpeedUnitsPerSec_ = 0.0f;
    }

    if (!dashing_ && grounded_ && distXZ > kWalkMoveEpsilon) {
        // Project actual ground motion into pelvis frame so stride direction
        // and phase speed stay locked to real walking velocity (including
        // analog stick throttle, crouch/aim speed, leg damage, Leg Circuits,
        // and wall-sliding — never running in place when blocked).
        const float actDirX = actualDx / distXZ;
        const float actDirZ = actualDz / distXZ;
        const float sinP = std::sin(rig.pelvisYaw);
        const float cosP = std::cos(rig.pelvisYaw);
        const float forwardWeight = actDirX * sinP + actDirZ * cosP;
        const float strafeWeight = -actDirX * cosP + actDirZ * sinP;
        const float actualSpeed = distXZ / dt;
        float refStanceSpeed = rig.build().speed;
        if (crouched_) {
            refStanceSpeed *= kCrouchSpeedScale;
        } else if (input.raiseArms()) {
            refStanceSpeed *= kAimWalkSpeedScale;
        }
        const float strideScale = RobotRig::walkStrideScale(actualSpeed, refStanceSpeed);
        const float prevPhase = walkPhase_;
        walkPhase_ += rig.walkPhaseDelta(distXZ, raiseBlend_, forwardWeight, strafeWeight,
                                         strideScale);
        const int prevStep = static_cast<int>(std::floor((prevPhase + PI * 0.5f) / PI));
        const int currStep = static_cast<int>(std::floor((walkPhase_ + PI * 0.5f) / PI));
        if (currStep > prevStep && footstepCallback_) {
            const bool leftFoot = (currStep & 1) != 0;
            footstepCallback_(rig.footWorld(leftFoot));
        }
        if (walkPhase_ > 2.0f * PI * 1000.0f) {
            walkPhase_ = std::fmod(walkPhase_, 2.0f * PI);
        }
        rig.poseWalk(walkPhase_, dt, raiseBlend_, forwardWeight, strafeWeight, strideScale);
        rig.swaggerAimYaw *= swayScale_;
        rig.swaggerAimPitch *= swayScale_;
    } else if (!dashing_ && grounded_ && std::fabs(pelvisTurnStep) > 1e-4f) {
        // Realistic pivot-in-place stepping & rhythmic upper-body sway while legs
        // rotate around (e.g. A -> D / D -> A turnaround): ~3 alternating footsteps
        // per 180-deg turn with clear weight-shift sway/bob/roll so first-person
        // players immediately feel the legs actively stepping around.
        const float prevPhase = walkPhase_;
        walkPhase_ += std::fabs(pelvisTurnStep) * 3.0f;
        const int prevStep = static_cast<int>(std::floor((prevPhase + PI * 0.5f) / PI));
        const int currStep = static_cast<int>(std::floor((walkPhase_ + PI * 0.5f) / PI));
        if (currStep > prevStep && footstepCallback_) {
            const bool leftFoot = (currStep & 1) != 0;
            footstepCallback_(rig.footWorld(leftFoot));
        }
        if (walkPhase_ > 2.0f * PI * 1000.0f) {
            walkPhase_ = std::fmod(walkPhase_, 2.0f * PI);
        }
        rig.poseWalk(walkPhase_, dt, raiseBlend_, 0.35f,
                     pelvisTurnStep >= 0.0f ? 0.90f : -0.90f, 0.92f);
        // Emphasize foot-to-foot weight-shift sway during in-place pivot turns
        // so first-person view clearly conveys active leg turning motion.
        rig.swaggerRoll *= 1.65f;
        rig.swaggerSway *= 1.65f;
        rig.swaggerBob *= 1.65f;
        rig.swaggerAimYaw *= swayScale_;
        rig.swaggerAimPitch *= swayScale_;
    } else {
        rig.settleWalk(dt);
    }
    rig.poseJump();

    // 7. Damage flash decay.
    if (rig.flashTimer > 0.0f) {
        rig.flashTimer = std::max(0.0f, rig.flashTimer - dt);
    }
    // Shield hit flash decay.
    if (rig.shieldFlashTimer > 0.0f) {
        rig.shieldFlashTimer = std::max(0.0f, rig.shieldFlashTimer - dt);
    }
    // Screen-edge weapon-hit glow decay (green for shield hits, red for body hits).
    constexpr float kShieldEdgeGlowDuration = 0.55f;
    constexpr float kBodyEdgeGlowDuration = 0.65f;
    if (shieldEdgeGlow_ > 0.0f) {
        shieldEdgeGlow_ = std::max(0.0f, shieldEdgeGlow_ - dt / kShieldEdgeGlowDuration);
    }
    if (bodyEdgeGlow_ > 0.0f) {
        bodyEdgeGlow_ = std::max(0.0f, bodyEdgeGlow_ - dt / kBodyEdgeGlowDuration);
    }
}

void PlayerRobot::syncAimPitch(const Vector3& aimPoint) {
    rig.aimArmsAt(aimPoint, raiseBlend_);
}

bool PlayerRobot::tryJump() {
    if (!canJump()) return false;

    const float height = kJumpHeight * speedScale();
    verticalVelocity_ = std::sqrt(2.0f * kJumpGravity * height);
    grounded_ = false;
    jumpjetActive_ = false;
    rig.startJumpCrouch();
    return true;
}

bool PlayerRobot::tryActivateJumpjet() {
    if (grounded_ || jumpjetActive_ || !canActivateJumpjet()) return false;

    jumpjetActive_ = true;
    jumpjetRegenTimer_ = kJumpjetRegenDelay;
    return true;
}

bool PlayerRobot::canJump() const { return speedScale() > 0.0f; }

bool PlayerRobot::canActivateJumpjet() const {
    return jumpJetsInstalled_ && speedScale() >= 1.0f && jumpjetFuel_ > 0.0f;
}

void PlayerRobot::updateVerticalMotion(float dt) {
    // Ground under the feet: the underground basement + access ramp when
    // inside the basement footprint below street level, or the highway /
    // walkable building floors / sand dunes / traversable craters on the surface.
      float ground = 0.0f;
      const bool inBasementZone =
          arena_ != nullptr && arena_->inBasementHorizontalBounds(position.x, position.z, 6.0f);
      const bool undergroundBasement = inBasementZone && position.y < -0.45f;
      if (arena_ != nullptr) {
          ground = arena_->basementGroundHeight(position, position.y, kMaxStepUp, nullptr);
      }
      if (!undergroundBasement &&
          (arena_ == nullptr || !arena_->inBasementRampOpening(position.x, position.z, 0.35f))) {
          if (arena_ != nullptr) {
              const float terrain = arena_->terrainGroundHeight(position);
              if (std::fabs(terrain) > 1e-4f) {
                  // Signed terrain elevation: hills lift above 0, traversable craters dip below 0.
                  ground = (ground < -0.01f) ? std::max(ground, terrain) : terrain;
              }
          }
          if (highway_ != nullptr) {
              const float h = highway_->groundHeight(position, position.y, kMaxStepUp, nullptr);
              if (h > 1e-4f) ground = std::max(ground, h);
          }
          if (arena_ != nullptr) {
              const float f = arena_->floorGroundHeight(position, position.y, kMaxStepUp);
              if (f > 1e-4f) ground = std::max(ground, f);
          }
      }

    if (grounded_) {
        if (position.y - ground > kMaxStepUp) {
            grounded_ = false;  // walked off an edge: fall from here
        } else {
            position.y = ground;
            verticalVelocity_ = 0.0f;
            return;
        }
    }

    verticalVelocity_ -= kJumpGravity * dt;
    if (jumpjetActive_) {
        verticalVelocity_ += (kJumpjetThrust * jumpjetThrustScale_) * dt;
        verticalVelocity_ = std::min(verticalVelocity_, kJumpjetMaxRise * jumpjetThrustScale_);
    } else {
        verticalVelocity_ = std::max(verticalVelocity_, -kJumpTerminalFall);
    }

    const float previousY = position.y;
    position.y += verticalVelocity_ * dt;

    // Jump-through: rising into a FloorPanel slab from below breaks it at
    // once (death listeners fire for debris/collapse) and keeps the climb
    // going — the slab never bonks the jump.
    if (arena_ != nullptr && verticalVelocity_ > 0.0f) {
        BuildingPiece* slab = nullptr;
        const float underside =
            arena_->floorUndersideAbove(position, previousY, &slab);
        if (slab != nullptr && position.y + rig.build().topHeight >= underside - 0.05f) {
            damageSystem_.applyDamage(*slab, 1.0e6f, position);
        }
    }

    // Ceiling bonk: rising into the highway deck underside or basement roof
    // slab stops the climb cleanly.
    if (highway_ != nullptr && verticalVelocity_ > 0.0f) {
        const float ceiling = highway_->ceilingAbove(position, previousY);
        if (position.y >= ceiling - 0.05f) {
            position.y = ceiling - 0.05f;
            verticalVelocity_ = 0.0f;
        }
    }
    if (arena_ != nullptr && verticalVelocity_ > 0.0f) {
        const float bCeiling = arena_->basementCeilingAbove(position, previousY);
        const float maxFootY = bCeiling - rig.build().topHeight - 0.05f;
        if (bCeiling < 1.0e20f && position.y >= maxFootY) {
            position.y = std::max(ground, maxFootY);
            verticalVelocity_ = 0.0f;
        }
    }

    if (position.y > ground) return;

    position.y = ground;
    grounded_ = true;
    jumpjetActive_ = false;
    if (verticalVelocity_ < -3.0f) rig.triggerLanding();
    verticalVelocity_ = 0.0f;
}

void PlayerRobot::respawnAt(const Vector3& spawnPos, float facingYaw,
                            const SkillSystem& skills) {
    position = spawnPos;
    yaw = facingYaw;
    rig.position = spawnPos;
    rig.yaw = facingYaw;
    rig.pelvisYaw = facingYaw;
    rig.visible = true;
    rig.flashTimer = 0.0f;
    rig.shieldFlashTimer = 0.0f;
    shieldEdgeGlow_ = 0.0f;
    bodyEdgeGlow_ = 0.0f;
    rig.armDestroyed[0] = false;
    rig.armDestroyed[1] = false;
    rig.legDestroyed[0] = false;
    rig.legDestroyed[1] = false;

    verticalVelocity_ = 0.0f;
    grounded_ = true;
    crouched_ = false;
    turningAround_ = false;
    jumpjetActive_ = false;
    dashing_ = false;
    dashDistTraveled_ = 0.0f;
    dashEnergySpent_ = 0.0f;
    dashRegenTimer_ = 0.0f;
    jumpjetRegenTimer_ = 0.0f;
    walkPhase_ = 0.0f;
    raiseBlend_ = 0.0f;
    actualSpeedUnitsPerSec_ = 0.0f;
    displaySpeedUnitsPerSec_ = 0.0f;
    rig.setJumpAirborne(false);
    rig.setJumpjetActive(false);
    rig.setCrouched(false);
    rig.setDashing(false);
    rig.settleWalk(1.0f);
    rig.updateJumpAnimation(1.0f);
    rig.poseJump();

    // Restore full chassis & limb vitals, then re-apply RPG skill bonuses at 100% HP.
    const RobotBuild& profile = rig.build();
    parts[static_cast<int>(RobotPart::Torso)] = {profile.torsoHealth, profile.torsoHealth, false};
    parts[static_cast<int>(RobotPart::Head)] = {profile.headHealth, profile.headHealth, false};
    for (const RobotPart p : {RobotPart::ArmL, RobotPart::ArmR}) {
        parts[static_cast<int>(p)] = {profile.armHealth, profile.armHealth, false};
    }
    for (const RobotPart p : {RobotPart::LegL, RobotPart::LegR}) {
        parts[static_cast<int>(p)] = {profile.legHealth, profile.legHealth, false};
    }
    health = maxHealth = profile.torsoHealth;
    shield = maxShield = profile.shield;
    shieldRechargeTimer = 0.0f;
    energy = maxEnergy = profile.maxEnergy;
    energyRegenRate = profile.energyRegen;
    jumpJetsInstalled_ = true;
    for (int i = 0; i < kRobotPartCount; ++i) rig.partHidden[i] = false;
    applySkills(skills, /*preserveCurrentHp=*/false);
    jumpjetFuel_ = maxJumpjetFuel_;
    dashFuel_ = maxDashFuel_;
    damageSystem_.registerEntity(*this);
}

void PlayerRobot::setPartTierBonuses(const RobotPartTiers& tiers, bool preserveCurrentHp) {
    partTiers_ = tiers;
    const RobotBuild& profile = rig.build();
    const auto partMultFor = [](int tier) {
        return (tier >= 2) ? RobotPartTiers::kTier2PartStatMult : 1.0f;
    };

    // Legs: +15% movement speed per Tier 2 leg (+30% with both legs Tier 2).
    const int t2Legs = (tiers.legL >= 2 ? 1 : 0) + (tiers.legR >= 2 ? 1 : 0);
    legTierSpeedScale_ = 1.0f + 0.15f * static_cast<float>(t2Legs);
    jumpjetThrustScale_ = partMultFor(tiers.jumpJets);

    // Reactor: +30% max energy & +30% energy regen.
    const float nextMaxEnergy = profile.maxEnergy * partMultFor(tiers.reactor);
    if (!preserveCurrentHp && nextMaxEnergy > maxEnergy) {
        energy = std::min(nextMaxEnergy, energy + (nextMaxEnergy - maxEnergy));
    } else {
        energy = std::min(energy, nextMaxEnergy);
    }
    maxEnergy = nextMaxEnergy;
    energyRegenRate = profile.energyRegen * partMultFor(tiers.reactor) * skillEnergyRegenMult_;

    // Torso shield capacity: +30% with Tier 2 Torso.
    const float nextMaxShield = profile.shield * partMultFor(tiers.torso);
    if (!preserveCurrentHp && nextMaxShield > maxShield) {
        shield = std::min(nextMaxShield, shield + (nextMaxShield - maxShield));
    } else {
        shield = std::min(shield, nextMaxShield);
    }
    maxShield = nextMaxShield;

    // Jump jets: +30% max fuel with Tier 2 Jump Jets.
    const float nextMaxFuel =
        jumpJetsInstalled_
            ? (profile.maxJumpjetFuel * partMultFor(tiers.jumpJets) * skillJumpFuelMult_)
            : 0.0f;
    if (!preserveCurrentHp && nextMaxFuel > maxJumpjetFuel_) {
        jumpjetFuel_ = std::min(nextMaxFuel, jumpjetFuel_ + (nextMaxFuel - maxJumpjetFuel_));
    } else {
        jumpjetFuel_ = std::min(jumpjetFuel_, nextMaxFuel);
    }
    maxJumpjetFuel_ = nextMaxFuel;
    if (!jumpJetsInstalled_) jumpjetActive_ = false;

    // Sectional part max HP: base * partTierMult (+30% for T2) * skillHpMult.
    float baseMax[static_cast<int>(RobotPart::Count)]{};
    baseMax[static_cast<int>(RobotPart::Torso)] = profile.torsoHealth * partMultFor(tiers.torso);
    baseMax[static_cast<int>(RobotPart::Head)] = profile.headHealth * partMultFor(tiers.head);
    baseMax[static_cast<int>(RobotPart::ArmL)] = profile.armHealth * partMultFor(tiers.armL);
    baseMax[static_cast<int>(RobotPart::ArmR)] = profile.armHealth * partMultFor(tiers.armR);
    baseMax[static_cast<int>(RobotPart::LegL)] = profile.legHealth * partMultFor(tiers.legL);
    baseMax[static_cast<int>(RobotPart::LegR)] = profile.legHealth * partMultFor(tiers.legR);
    for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
        const float newMax = baseMax[i] * skillHpMult_;
        PartVitals& pv = parts[i];
        if (!preserveCurrentHp && !pv.destroyed && newMax > pv.max) {
            pv.health = std::min(newMax, pv.health + (newMax - pv.max));
        } else if (pv.health > newMax) {
            pv.health = newMax;
        }
        pv.max = newMax;
    }
    maxHealth = parts[static_cast<int>(RobotPart::Torso)].max;
    if (!parts[static_cast<int>(RobotPart::Torso)].destroyed &&
        !parts[static_cast<int>(RobotPart::Head)].destroyed) {
        health = parts[static_cast<int>(RobotPart::Torso)].health;
    }
}

void PlayerRobot::applySkills(const SkillSystem& skills, bool preserveCurrentHp) {
    speedBonusScale_ = skills.speedMultiplier();
    swayScale_ = skills.armSwayMultiplier();
    dashRegenSpeedScale_ = skills.dashRegenMultiplier();
    skillEnergyRegenMult_ = skills.energyRegenMultiplier();
    skillJumpFuelMult_ = skills.jumpFuelMultiplier();
    skillHpMult_ = skills.healthMultiplier();
    setPartTierBonuses(partTiers_, preserveCurrentHp);
}

void PlayerRobot::updateJumpjetFuel(float dt) {
    if (!jumpJetsInstalled_) {
        jumpjetActive_ = false;
        jumpjetFuel_ = 0.0f;
        return;
    }
    if (jumpjetActive_) {
        jumpjetFuel_ = std::max(0.0f, jumpjetFuel_ - dt);
        jumpjetRegenTimer_ = kJumpjetRegenDelay;
        if (jumpjetFuel_ <= 0.0f) jumpjetActive_ = false;
        return;
    }

    if (jumpjetRegenTimer_ > 0.0f) {
        jumpjetRegenTimer_ = std::max(0.0f, jumpjetRegenTimer_ - dt);
    }
    if (jumpjetRegenTimer_ <= 0.0f && jumpjetFuel_ < maxJumpjetFuel_) {
        jumpjetFuel_ = std::min(maxJumpjetFuel_, jumpjetFuel_ + kJumpjetRegenRate * dt);
    }
}

void PlayerRobot::updateDashFuel(float dt) {
    if (dashing_) return;  // fuel refills continuously once a dash ends

    if (dashFuel_ < maxDashFuel_) {
        const float effDt = dt * dashRegenSpeedScale_;
        dashFuel_ = std::min(maxDashFuel_,
                             dashFuel_ + (maxDashFuel_ / kDashCooldown) * effDt);
    }
    dashRegenTimer_ =
        (dashFuel_ < maxDashFuel_)
            ? ((maxDashFuel_ - dashFuel_) / std::max(0.01f, maxDashFuel_)) * kDashCooldown
            : 0.0f;
}

void PlayerRobot::draw() const { rig.draw(); }

void PlayerRobot::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    // Whole-body damage has already been applied by DamageSystem (torso-
    // mirrored health). This hook also runs with amount 0 when a shield
    // fully absorbed a section hit: only real body damage flashes red.
    if (amount > 0.0f) {
        if (health > 0.0f) rig.flashTimer = kDamageFlashTime;
        if (lastDamageWasWeaponFire && shield <= 0.0f) {
            bodyEdgeGlow_ = std::min(
                1.0f, std::max(bodyEdgeGlow_, 0.72f) + std::clamp(amount * 0.014f, 0.14f, 0.32f));
            shieldEdgeGlow_ = 0.0f;
        }
    }
    parts[static_cast<int>(RobotPart::Torso)].health = health;
    if (health <= 0.0f) parts[static_cast<int>(RobotPart::Torso)].destroyed = true;
}

void PlayerRobot::takeShieldDamage(float absorbed, const Vector3& /*hitPoint*/) {
    // Any shield absorption (full or overflow) flashes the green overlay,
    // even when the last shield points are spent by this hit.
    if (health > 0.0f) {
        rig.shieldFlashTimer = kShieldFlashTime;
        if (lastDamageWasWeaponFire && absorbed > 0.0f) {
            shieldEdgeGlow_ = std::min(
                1.0f, std::max(shieldEdgeGlow_, 0.68f) + std::clamp(absorbed * 0.012f, 0.12f, 0.30f));
        }
    }
}

void PlayerRobot::takePartDamage(RobotPart part, float amount, const Vector3& /*hitPoint*/) {
    // `amount` is the post-shield damage; the shield never removes section HP.
    if (health <= 0.0f || amount <= 0.0f) return;
    PartVitals& vital = parts[static_cast<int>(part)];
    if (vital.destroyed) return;

    vital.health = std::max(0.0f, vital.health - amount);
    rig.flashTimer = kDamageFlashTime;
    if (lastDamageWasWeaponFire && shield <= 0.0f) {
        bodyEdgeGlow_ = std::min(
            1.0f, std::max(bodyEdgeGlow_, 0.72f) + std::clamp(amount * 0.014f, 0.14f, 0.32f));
        shieldEdgeGlow_ = 0.0f;
    }
    if (vital.health > 0.0f) {
        if (part == RobotPart::Torso) health = vital.health;  // torso mirrors overall health
        return;
    }

    // The section just died — apply its destruction effect.
    vital.destroyed = true;
    switch (part) {
        case RobotPart::Torso:
        case RobotPart::Head:
            // Destroying the torso or the head destroys the robot; Damageable
            // health is torso-mirrored, and head death forces it to zero so
            // the DamageSystem death listeners (game over) fire.
            health = 0.0f;
            break;
        case RobotPart::ArmL:
        case RobotPart::ArmR: {
            const bool left = part == RobotPart::ArmL;
            rig.armDestroyed[left ? 0 : 1] = true;
            if (debris_ != nullptr) {
                debris_->spawnBurst(rig.armBurstPoint(left), kArmDebrisSize, kArmDebrisCount,
                                    PieceType::Count);
            }
            break;
        }
        case RobotPart::LegL:
        case RobotPart::LegR:
            rig.legDestroyed[part == RobotPart::LegL ? 0 : 1] = true;
            break;
        default:
            break;
    }
}

float PlayerRobot::speedScale() const {
    const bool leftDead = parts[static_cast<int>(RobotPart::LegL)].destroyed;
    const bool rightDead = parts[static_cast<int>(RobotPart::LegR)].destroyed;
    if (leftDead && rightDead) return kRobotNoLegSpeedScale;
    if (leftDead || rightDead) return kRobotOneLegSpeedScale;
    return 1.0f;
}

float PlayerRobot::dashSpeedScale() const {
    const float walkScale = speedScale();
    return (walkScale > 0.0f) ? walkScale : robotMove::kNoLegDashSpeedScale;
}

void PlayerRobot::cancelDash() {
    if (!dashing_) return;
    dashing_ = false;
    dashDistTraveled_ = 0.0f;
    dashEnergySpent_ = 0.0f;
    dashRegenTimer_ =
        ((maxDashFuel_ - dashFuel_) / std::max(0.01f, maxDashFuel_)) * kDashCooldown;
}

void PlayerRobot::applyDashStumble(const Vector3& worldDir, float speed, float duration,
                                   float localPitchRad, float localRollRad) {
    cancelDash();
    const float len = std::hypot(worldDir.x, worldDir.z);
    if (len > 1e-4f) {
        stumbleVel_ = Vector3{(worldDir.x / len) * speed, 0.0f, (worldDir.z / len) * speed};
    } else {
        stumbleVel_ = Vector3{};
    }
    stumbleDuration_ = std::max(0.15f, duration);
    stumbleTimer_ = stumbleDuration_;
    stumbleLocalPitch_ = localPitchRad;
    stumbleLocalRoll_ = localRollRad;
    rig.stumblePitch = localPitchRad * 0.65f;
    rig.stumbleRoll = localRollRad * 0.65f;
}

float PlayerRobot::totalPartsHealth() const {
    float total = 0.0f;
    for (const PartVitals& vital : parts) total += vital.health;
    return total;
}
