#include "player/PlayerRobot.hpp"

#include "core/Input.hpp"
#include "world/Arena.hpp"

namespace {
/** Angular speed of the leg-swing sine wave while walking (rad/s). */
constexpr float kWalkCycleSpeed = 10.0f;
/** Peak leg swing angle while walking (radians). */
constexpr float kWalkAmplitude = 0.55f;
/** How quickly idle legs settle back to standing (higher = snappier). */
constexpr float kWalkSettleRate = 10.0f;
/** Clamp for the arm aim pitch so the arms never fold into the torso. */
constexpr float kMaxArmPitch = 1.25f;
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

void PlayerRobot::update(float dt, const InputManager& input, float aimYaw, float aimPitch) {
    if (dt <= 0.0f) return;

    // 1. Aiming: the camera controller owns the look angles; the body and
    //    arms follow them.
    yaw = aimYaw;
    aimPitch_ = aimPitch;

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

    // 3. Resolve collisions against arena walls and obstacle boxes.
    position.y = 0.0f;
    if (arena_) arena_->collide(position, kRobotRadius);

    // 4. Sync the rig to the simulated state.
    rig.position = position;
    rig.yaw = yaw;

    // 5. Animate: arms track the aim pitch, legs swing while walking.
    const float pitch = std::max(-kMaxArmPitch, std::min(kMaxArmPitch, aimPitch_));
    rig.armPivotX = -pitch;

    if (moving) {
        walkPhase_ += dt * kWalkCycleSpeed;
        const float swing = std::sin(walkPhase_) * kWalkAmplitude;
        rig.legLeftX = swing;
        rig.legRightX = -swing;
    } else {
        // Settle back to a standing pose, frame-rate independent.
        const float settle = 1.0f - std::exp(-kWalkSettleRate * dt);
        rig.legLeftX += -rig.legLeftX * settle;
        rig.legRightX += -rig.legRightX * settle;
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
