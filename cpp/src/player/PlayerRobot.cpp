#include "player/PlayerRobot.hpp"

#include "core/Input.hpp"
#include "world/Arena.hpp"
#include "world/DebrisSystem.hpp"

namespace {
/** Angular speed of the leg-swing sine wave while walking (rad/s). */
constexpr float kWalkCycleSpeed = 10.0f;
/** How quickly the arm stance blends between hip-fire and raised aim. */
constexpr float kRaiseBlendRate = 12.0f;
/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
/** Chunks spawned when an arm shatters. */
constexpr int kArmDebrisCount = 8;
constexpr float kArmDebrisSize = 0.55f;
}  // namespace

PlayerRobot::PlayerRobot(shared::Writer& writer, DamageSystem& damageSystem, const Arena* arena,
                         DebrisSystem* debris)
    : writer_(writer), arena_(arena), debris_(debris) {
    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = yaw;
    health = 100.0f;
    shield = maxShield = kPlayerShield;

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

    // Seed the shared state before AIRobot starts its worker. The worker may
    // tick immediately, and a zeroed player position would look like a target
    // at the arena center, giving the AI a free opening shot at the spawn.
    writer_.setPlayerPosition(position);
    writer_.setPlayerYaw(yaw);
    writer_.setPlayerHealth(health);

    damageSystem.registerEntity(*this);
}

void PlayerRobot::update(float dt, const InputManager& input, float aimYaw,
                         const Vector3& aimPoint) {
    if (dt <= 0.0f) return;

    // 1. Aiming: the camera controller owns the look angles; the body and
    //    arms follow them.
    yaw = aimYaw;

    // 2. WASD movement relative to yaw (normalized so diagonals aren't faster).
    //    Destroyed legs slow the robot: one leg halves the speed, both
    //    immobilize it.
    const float moveX = (input.right() ? 1.0f : 0.0f) - (input.left() ? 1.0f : 0.0f);
    const float moveZ = (input.forward() ? 1.0f : 0.0f) - (input.back() ? 1.0f : 0.0f);
    const bool moving = moveX != 0.0f || moveZ != 0.0f;

    if (moving) {
        const float len = std::sqrt(moveX * moveX + moveZ * moveZ);
        const float sinY = std::sin(yaw);
        const float cosY = std::cos(yaw);
        // forward = (sin, 0, cos); right = forward x up = (-cos, 0, sin)
        const float dirX = (sinY * moveZ - cosY * moveX) / len;
        const float dirZ = (cosY * moveZ + sinY * moveX) / len;
        const float speed = kPlayerSpeed * speedScale();
        position.x += dirX * speed * dt;
        position.z += dirZ * speed * dt;

        // Twist the pelvis (lower torso + legs) toward the movement direction;
        // it keeps its last facing while idle.
        const float moveYaw = std::atan2(dirX, dirZ);
        float dyaw = moveYaw - rig.pelvisYaw;
        dyaw = std::atan2(std::sin(dyaw), std::cos(dyaw));
        rig.pelvisYaw += dyaw * (1.0f - std::exp(-kPelvisTurnRate * dt));
    }

    // 3. Resolve collisions against arena walls and building pieces.
    position.y = 0.0f;
    if (arena_) arena_->collide(position, kRobotRadius);

    // 4. Sync the rig to the simulated state.
    rig.position = position;
    rig.yaw = yaw;

    // 5. Animate: arms point at the aim point (hip level by default, raised
    //    while Shift is held); legs swing while walking.
    const float dx = aimPoint.x - position.x;
    const float dz = aimPoint.z - position.z;
    const float horiz = std::sqrt(dx * dx + dz * dz);
    float pitch;
    if (horiz > 0.05f) {
        pitch = std::atan2(aimPoint.y - kRobotShoulderHeight, horiz);
    } else {
        pitch = aimPoint.y >= kRobotShoulderHeight ? RobotRig::kMaxArmPitch
                                                   : -RobotRig::kMaxArmPitch;
    }
    const float targetRaise = input.raiseArms() ? 1.0f : 0.0f;
    raiseBlend_ += (targetRaise - raiseBlend_) * (1.0f - std::exp(-kRaiseBlendRate * dt));
    rig.aimArms(pitch, raiseBlend_);

    if (moving) {
        walkPhase_ += dt * kWalkCycleSpeed;
        rig.poseWalk(walkPhase_, dt);
    } else {
        rig.settleWalk(dt);
    }

    // 6. Damage flash decay.
    if (rig.flashTimer > 0.0f) {
        rig.flashTimer -= dt;
    }

    // 7. Publish state to the shared state for the AI worker.
    writer_.setPlayerPosition(position);
    writer_.setPlayerYaw(yaw);
    writer_.setPlayerHealth(health);
}

void PlayerRobot::draw() const { rig.draw(); }

void PlayerRobot::takeDamage(float /*amount*/, const Vector3& /*hitPoint*/) {
    // Whole-body damage has already been applied by DamageSystem (torso-
    // mirrored health). This hook also runs with amount 0 when a shield
    // fully absorbed a hit, so it is purely flash/sync feedback.
    if (health > 0.0f) rig.flashTimer = kDamageFlashTime;
    parts[static_cast<int>(RobotPart::Torso)].health = health;
    if (health <= 0.0f) parts[static_cast<int>(RobotPart::Torso)].destroyed = true;
    // Publish immediately so the AI worker sees it on its next tick.
    writer_.setPlayerHealth(health);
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
        writer_.setPlayerHealth(health);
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
    writer_.setPlayerHealth(health);
}

float PlayerRobot::speedScale() const {
    const bool leftDead = parts[static_cast<int>(RobotPart::LegL)].destroyed;
    const bool rightDead = parts[static_cast<int>(RobotPart::LegR)].destroyed;
    if (leftDead && rightDead) return 0.0f;   // immobilized
    if (leftDead || rightDead) return 0.5f;   // half speed on one dead leg
    return 1.0f;
}

float PlayerRobot::totalPartsHealth() const {
    float total = 0.0f;
    for (const PartVitals& vital : parts) total += vital.health;
    return total;
}
