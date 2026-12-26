#include "player/PlayerRobot.hpp"

#include "core/Input.hpp"
#include "rpg/SkillSystem.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/DebrisSystem.hpp"
#include "world/Highway.hpp"

namespace {
/** Angular speed of the leg-swing sine wave while walking (rad/s). */
constexpr float kWalkCycleSpeed = 10.0f;
/** Walk-cycle speed multiplier while crouched (slower, heavier steps). */
constexpr float kCrouchWalkCycleScale = 0.5f;
/** How quickly the arm stance blends between hip-fire and raised aim. */
constexpr float kRaiseBlendRate = 12.0f;
/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
/** Chunks spawned when an arm shatters. */
constexpr int kArmDebrisCount = 8;
constexpr float kArmDebrisSize = 0.55f;
}  // namespace

PlayerRobot::PlayerRobot(DamageSystem& damageSystem, const Arena* arena, DebrisSystem* debris)
    : arena_(arena), debris_(debris), damageSystem_(damageSystem), rig(standardBuild()) {
    rig.setShoulderRockets(/*rightSide=*/true, /*leftSide=*/false);
    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = yaw;
    health = kPlayerHealth;
    shield = maxShield = kPlayerShield;
    energy = maxEnergy = kLaserEnergyMax;
    energyRegenRate = kLaserEnergyRegen;

    // Sectional health: torso (mirrors Damageable::health), head, arms, legs.
    parts[static_cast<int>(RobotPart::Torso)] = {health, health, false};
    parts[static_cast<int>(RobotPart::Head)] = {robotVitals::kHeadHealth,
                                                robotVitals::kHeadHealth, false};
    for (const RobotPart part : {RobotPart::ArmL, RobotPart::ArmR}) {
        parts[static_cast<int>(part)] = {robotVitals::kArmHealth, robotVitals::kArmHealth, false};
    }
    for (const RobotPart part : {RobotPart::LegL, RobotPart::LegR}) {
        parts[static_cast<int>(part)] = {robotVitals::kLegHealth, robotVitals::kLegHealth, false};
    }

    damageSystem.registerEntity(*this);
}

void PlayerRobot::update(float dt, const InputManager& input, float aimYaw,
                         const Vector3& aimPoint) {
    if (dt <= 0.0f) return;

    // 1. Aiming: the camera controller owns the look angles; the body and
    //    arms follow them.
    yaw = aimYaw;

    // 2. Dash input: Ctrl + a movement key ignites a dash (grounded or
    //    airborne) that locks the normalized movement direction for its
    //    duration. The single dash charge is spent at ignition; destroyed
    //    legs (speedScale 0) and an unready cooldown block the dash.
    if (input.dashPressed() && !dashing_ && speedScale() > 0.0f &&
        dashFuel_ >= kDashFuelCost) {
        const float mx = (input.right() ? 1.0f : 0.0f) - (input.left() ? 1.0f : 0.0f);
        const float mz = (input.forward() ? 1.0f : 0.0f) - (input.back() ? 1.0f : 0.0f);
        if (mx != 0.0f || mz != 0.0f) {
            const float len = std::sqrt(mx * mx + mz * mz);
            const float sinY = std::sin(yaw);
            const float cosY = std::cos(yaw);
            // forward = (sin, 0, cos); right = forward x up = (-cos, 0, sin)
            dashDir_ = Vector3{(sinY * mz - cosY * mx) / len, 0.0f,
                               (cosY * mz + sinY * mx) / len};
            dashing_ = true;
            dashTimer_ = kDashDuration;
            dashFuel_ -= kDashFuelCost;
        }
    }

    // 3. Jump input: Space launches from the ground, then re-triggers the
    //    jumpjets in the air. Holding sustains an active jumpjet. Jump input
    //    is ignored while dashing — the dash owns the robot for its duration.
    if (!dashing_) {
        if (input.jumpPressed()) {
            if (grounded_) {
                tryJump();
            } else {
                tryActivateJumpjet();
            }
        }
        if (jumpjetActive_ &&
            (!input.jumpHeld() || jumpjetFuel_ <= 0.0f || !canActivateJumpjet())) {
            jumpjetActive_ = false;
        }
    }

    // 4. WASD movement relative to yaw (normalized so diagonals aren't faster).
    //    Destroyed legs slow the robot: one leg halves the speed, both
    //    immobilize it. Holding C while grounded crouches and slows walking to
    //    a quarter speed; aiming (Shift) slows walking by 25% instead — the
    //    crouch multiplier is never stacked with the aim penalty. The same
    //    movement applies while airborne for air control (uncrouched). An
    //    active dash overrides all of it: the locked dash direction at 2.5x
    //    base speed, grounded or airborne. `intendedSpeed` (the horizontal
    //    speed driving this frame's movement) feeds ram damage on collision.
    const float moveX = (input.right() ? 1.0f : 0.0f) - (input.left() ? 1.0f : 0.0f);
    const float moveZ = (input.forward() ? 1.0f : 0.0f) - (input.back() ? 1.0f : 0.0f);
    const bool moving = moveX != 0.0f || moveZ != 0.0f;

    const float prevX = position.x;
    const float prevZ = position.z;
    float moveYaw = rig.pelvisYaw;
    float moveDirX = 0.0f;
    float moveDirZ = 0.0f;
    float intendedSpeed = 0.0f;
    if (dashing_) {
        // Dash movement: the locked direction at 2.5x base speed (leg damage
        // and Leg Circuits still scale it), bypassing the crouch/aim walk
        // modifiers. The timer decrements after moving so the ignition frame is
        // dash frame one and the dash covers exactly kDashDuration of motion.
        const float dashSpeed = kPlayerSpeed * speedBonusScale_ * kDashSpeedScale * speedScale();
        position.x += dashDir_.x * dashSpeed * dt;
        position.z += dashDir_.z * dashSpeed * dt;
        intendedSpeed = dashSpeed;
        moveDirX = dashDir_.x;
        moveDirZ = dashDir_.z;
        moveYaw = std::atan2(dashDir_.x, dashDir_.z);
    } else if (moving) {
        const float len = std::sqrt(moveX * moveX + moveZ * moveZ);
        const float sinY = std::sin(yaw);
        const float cosY = std::cos(yaw);
        // forward = (sin, 0, cos); right = forward x up = (-cos, 0, sin)
        const float dirX = (sinY * moveZ - cosY * moveX) / len;
        const float dirZ = (cosY * moveZ + sinY * moveX) / len;
        const bool crouchWalking = input.crouchHeld() && grounded_;
        float speed = kPlayerSpeed * speedBonusScale_ * speedScale();
        if (crouchWalking) {
            speed *= kCrouchSpeedScale;
        } else if (input.raiseArms()) {
            speed *= kAimWalkSpeedScale;
        }
        position.x += dirX * speed * dt;
        position.z += dirZ * speed * dt;
        intendedSpeed = speed;
        moveDirX = dirX;
        moveDirZ = dirZ;
        moveYaw = std::atan2(dirX, dirZ);
    }

    // Ground-height gate: ramp sides and deck rails wall off moves that would
    // need to climb more than kMaxStepUp; retrying the axes separately keeps
    // the robot sliding along the wall instead of stopping dead.
    if ((dashing_ || moving) && (highway_ != nullptr || arena_ != nullptr)) {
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
        dashTimer_ -= dt;
        if (dashTimer_ <= 0.0f) {
            dashing_ = false;
            dashTimer_ = 0.0f;
            // The cooldown starts when the dash ends; updateDashFuel is
            // suspended while dashing so the charge refills afterward.
            dashRegenTimer_ = kDashCooldown;
        }
    }

    // Twist the pelvis (lower torso + legs): toward the movement direction
    // while walking (the locked dash direction while dashing), toward the aim
    // direction while aiming (even when idle, so the side-step shuffle stays
    // lateral), keeping its last facing otherwise.
    {
        const float pelvisTarget =
            dashing_ ? moveYaw : (input.raiseArms() ? yaw : moveYaw);
        float dyaw = pelvisTarget - rig.pelvisYaw;
        dyaw = std::atan2(std::sin(dyaw), std::cos(dyaw));
        rig.pelvisYaw += dyaw * (1.0f - std::exp(-kPelvisTurnRate * dt));
    }

    // 5. Fuel + vertical physics + horizontal collision. Walking into a
    //    standing building piece grinds it: damage per second scales with the
    //    intended movement speed. A dash obliterates the piece on the first
    //    contact frame (death listeners spawn debris and feed the collapse
    //    trigger; the robot plows through the rubble next frame).
    updateJumpjetFuel(dt);
    updateDashFuel(dt);
    updateVerticalMotion(dt);
    if (arena_) {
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

    if (!dashing_ && moving && grounded_) {
        walkPhase_ += dt * kWalkCycleSpeed *
                      (crouched_ ? kCrouchWalkCycleScale : 1.0f);
        // Project world movement into pelvis frame: forward/backward input
        // uses a normal stride even while aiming; lateral strafing relative to
        // pelvis triggers the side-step shuffle.
        const float sinP = std::sin(rig.pelvisYaw);
        const float cosP = std::cos(rig.pelvisYaw);
        const float forwardWeight = moveDirX * sinP + moveDirZ * cosP;
        const float strafeWeight = -moveDirX * cosP + moveDirZ * sinP;
        rig.poseWalk(walkPhase_, dt, raiseBlend_, forwardWeight, strafeWeight);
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
}

void PlayerRobot::syncAimPitch(const Vector3& aimPoint) {
    const float dx = aimPoint.x - position.x;
    const float dz = aimPoint.z - position.z;
    const float horiz = std::sqrt(dx * dx + dz * dz);
    const float shoulderY = position.y + rig.visualYOffset + rig.build().shoulderY;
    float pitch;
    if (horiz > 0.05f) {
        pitch = std::atan2(aimPoint.y - shoulderY, horiz);
    } else {
        pitch = aimPoint.y >= shoulderY ? RobotRig::kMaxArmPitch
                                        : -RobotRig::kMaxArmPitch;
    }
    rig.aimArms(pitch, raiseBlend_);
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
    return speedScale() >= 1.0f && jumpjetFuel_ > 0.0f;
}

void PlayerRobot::updateVerticalMotion(float dt) {
    // Ground under the feet: the underground basement + access ramp when
    // below street level, or the highway / walkable building floors / sand
    // dunes on the surface.
      float ground = 0.0f;
      if (arena_ != nullptr) {
          ground = arena_->basementGroundHeight(position, position.y, kMaxStepUp, nullptr);
      }
      if (position.y >= -0.45f &&
          (arena_ == nullptr || !arena_->inBasementRampOpening(position.x, position.z, 0.35f))) {
          if (highway_ != nullptr) {
              const float h = highway_->groundHeight(position, position.y, kMaxStepUp, nullptr);
              if (h > 1e-4f) ground = std::max(ground, h);
          }
          if (arena_ != nullptr) {
              const float f = arena_->floorGroundHeight(position, position.y, kMaxStepUp);
              if (f > 1e-4f) ground = std::max(ground, f);
              const float hill = arena_->hillGroundHeight(position);
              if (hill > 1e-4f) ground = std::max(ground, hill);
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
        verticalVelocity_ += kJumpjetThrust * dt;
        verticalVelocity_ = std::min(verticalVelocity_, kJumpjetMaxRise);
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

void PlayerRobot::applySkills(const SkillSystem& skills, bool preserveCurrentHp) {
    speedBonusScale_ = skills.speedMultiplier();
    swayScale_ = skills.armSwayMultiplier();
    dashRegenSpeedScale_ = skills.dashRegenMultiplier();
    energyRegenRate = kLaserEnergyRegen * skills.energyRegenMultiplier();

    const float nextMaxFuel = kJumpjetFuelMax * skills.jumpFuelMultiplier();
    if (!preserveCurrentHp && nextMaxFuel > maxJumpjetFuel_) {
        jumpjetFuel_ = std::min(nextMaxFuel, jumpjetFuel_ + (nextMaxFuel - maxJumpjetFuel_));
    } else {
        jumpjetFuel_ = std::min(jumpjetFuel_, nextMaxFuel);
    }
    maxJumpjetFuel_ = nextMaxFuel;

    // Brace Defence (+10% health per point across every body section).
    const float hpMult = skills.healthMultiplier();
    float baseMax[static_cast<int>(RobotPart::Count)]{};
    baseMax[static_cast<int>(RobotPart::Torso)] = kPlayerHealth;
    baseMax[static_cast<int>(RobotPart::Head)] = robotVitals::kHeadHealth;
    baseMax[static_cast<int>(RobotPart::ArmL)] = robotVitals::kArmHealth;
    baseMax[static_cast<int>(RobotPart::ArmR)] = robotVitals::kArmHealth;
    baseMax[static_cast<int>(RobotPart::LegL)] = robotVitals::kLegHealth;
    baseMax[static_cast<int>(RobotPart::LegR)] = robotVitals::kLegHealth;
    for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
        const float newMax = baseMax[i] * hpMult;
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

void PlayerRobot::updateJumpjetFuel(float dt) {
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
    if (dashing_) return;  // the charge is spent at ignition; the cooldown
                           // starts when the dash ends

    if (dashRegenTimer_ > 0.0f) {
        const float effDt = dt * dashRegenSpeedScale_;
        dashRegenTimer_ = std::max(0.0f, dashRegenTimer_ - effDt);
        dashFuel_ = std::min(kDashFuelMax,
                             dashFuel_ + (kDashFuelMax / kDashCooldown) * effDt);
        if (dashRegenTimer_ <= 0.0f) dashFuel_ = kDashFuelMax;  // snap ready
    }
}

void PlayerRobot::draw() const { rig.draw(); }

void PlayerRobot::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    // Whole-body damage has already been applied by DamageSystem (torso-
    // mirrored health). This hook also runs with amount 0 when a shield
    // fully absorbed a section hit: only real body damage flashes red.
    if (amount > 0.0f && health > 0.0f) rig.flashTimer = kDamageFlashTime;
    parts[static_cast<int>(RobotPart::Torso)].health = health;
    if (health <= 0.0f) parts[static_cast<int>(RobotPart::Torso)].destroyed = true;
}

void PlayerRobot::takeShieldDamage(float /*absorbed*/, const Vector3& /*hitPoint*/) {
    // Any shield absorption (full or overflow) flashes the green overlay,
    // even when the last shield points are spent by this hit.
    if (health > 0.0f) rig.shieldFlashTimer = kShieldFlashTime;
}

void PlayerRobot::takePartDamage(RobotPart part, float amount, const Vector3& /*hitPoint*/) {
    // `amount` is the post-shield damage; the shield never removes section HP.
    if (health <= 0.0f || amount <= 0.0f) return;
    PartVitals& vital = parts[static_cast<int>(part)];
    if (vital.destroyed) return;

    vital.health = std::max(0.0f, vital.health - amount);
    rig.flashTimer = kDamageFlashTime;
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

float PlayerRobot::totalPartsHealth() const {
    float total = 0.0f;
    for (const PartVitals& vital : parts) total += vital.health;
    return total;
}
