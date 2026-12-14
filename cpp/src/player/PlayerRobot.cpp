#include "player/PlayerRobot.hpp"

#include "core/Input.hpp"
#include "world/Arena.hpp"

namespace {
/** Angular speed of the leg-swing sine wave while walking (rad/s). */
constexpr float kWalkCycleSpeed = 10.0f;
/** How quickly the arm stance blends between hip-fire and raised aim. */
constexpr float kRaiseBlendRate = 12.0f;
/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
}  // namespace

PlayerRobot::PlayerRobot(shared::Writer& writer, DamageSystem& damageSystem, const Arena* arena)
    : writer_(writer), arena_(arena) {
    rig.position = position;
    rig.yaw = yaw;
    health = 100.0f;
    damageSystem.registerEntity(*this);
}

void PlayerRobot::update(float dt, const InputManager& input, float aimYaw,
                         const Vector3& aimPoint) {
    if (dt <= 0.0f) return;

    // 1. Aiming: the camera controller owns the look angles; the body and
    //    arms follow them.
    yaw = aimYaw;

    // 2. WASD movement relative to yaw (normalized so diagonals aren't faster).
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
        position.x += dirX * kPlayerSpeed * dt;
        position.z += dirZ * kPlayerSpeed * dt;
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
        rig.poseWalk(walkPhase_);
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

void PlayerRobot::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    if (health <= 0.0f) return;
    // Double decrement — ported JS quirk (see header comment).
    health = std::max(0.0f, health - std::max(0.0f, amount));
    rig.flashTimer = kDamageFlashTime;
    // Publish immediately so the AI worker sees it on its next tick.
    writer_.setPlayerHealth(health);
}
