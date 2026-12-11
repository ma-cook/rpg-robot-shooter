#include "ai/AIRobot.hpp"

namespace {
/** How quickly the rig eases toward the worker's position (higher = tighter). */
constexpr float kInterpRate = 10.0f;
/** How quickly the rig eases toward the worker's yaw. */
constexpr float kYawInterpRate = 12.0f;

/** Angular speed of the leg-swing sine wave while moving (rad/s). */
constexpr float kWalkCycleSpeed = 10.0f;
/** Peak leg swing angle while walking (radians). */
constexpr float kWalkAmplitude = 0.55f;
/** How quickly idle legs settle back to standing (higher = snappier). */
constexpr float kWalkSettleRate = 10.0f;
/** Per-frame rig movement below this counts as standing still. */
constexpr float kWalkMoveEpsilon = 0.001f;

/** Clamp for the arm aim pitch so the arms never fold into the torso. */
constexpr float kMaxArmPitch = 1.25f;
/** Height of the shoulder pivots above the group origin (RobotFactory). */
constexpr float kShoulderHeight = 2.4f;
/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
}  // namespace

AIRobot::AIRobot(shared::State& state, DamageSystem& damageSystem)
    : reader_(state), writer_(state), worker_(state) {
    rig.position = position;
    rig.yaw = yaw;
    health = kAiHealth;

    // Seed the shared state with the spawn health: the worker treats
    // AI health <= 0 as dead, and the zero-initialized state would otherwise
    // make it skip hunting and firing from its very first tick.
    writer_.setAiHealth(health);
    publishedHealth_ = health;

    damageSystem.registerEntity(*this);
    worker_.start();
}

AIRobot::~AIRobot() { worker_.stop(); }

void AIRobot::onFire(std::function<void(const LaserShot&)> callback) {
    if (callback) fireCallbacks_.push_back(std::move(callback));
}

void AIRobot::update(float dt) {
    if (dt <= 0.0f) return;

    // 1. Consume any new snapshot from the worker (may trigger onFire).
    pollWorkerState();

    // 2. Interpolate position toward the worker-written position.
    const float alpha = 1.0f - std::exp(-kInterpRate * dt);
    const float prevX = rig.position.x;
    const float prevZ = rig.position.z;
    rig.position.x += (targetPos_.x - rig.position.x) * alpha;
    rig.position.y += (targetPos_.y - rig.position.y) * alpha;
    rig.position.z += (targetPos_.z - rig.position.z) * alpha;

    // 3. Interpolate yaw along the shortest arc (worker yaw wraps at ±PI).
    float dyaw = targetYaw_ - rig.yaw;
    dyaw = std::atan2(std::sin(dyaw), std::cos(dyaw));
    rig.yaw += dyaw * (1.0f - std::exp(-kYawInterpRate * dt));
    position = rig.position;
    yaw = rig.yaw;

    // 4. Aim: raise/lower the arms so the muzzles track the target point.
    const float dx = aimTarget_.x - rig.position.x;
    const float dz = aimTarget_.z - rig.position.z;
    const float dy = aimTarget_.y - kShoulderHeight;
    const float pitch = std::max(-kMaxArmPitch, std::min(
        kMaxArmPitch, std::atan2(dy, std::sqrt(dx * dx + dz * dz))));
    rig.armPivotX = -pitch;

    // 5. Animate: legs swing while the interpolation is actually moving.
    const float moved = std::sqrt((rig.position.x - prevX) * (rig.position.x - prevX) +
                                  (rig.position.z - prevZ) * (rig.position.z - prevZ));
    if (moved > kWalkMoveEpsilon) {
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

    // 7. Mirror health into the shared state so the worker stops hunting once dead.
    if (health != publishedHealth_) {
        publishedHealth_ = health;
        writer_.setAiHealth(health);
    }
}

void AIRobot::draw() const { rig.draw(); }

void AIRobot::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    const float dmg = std::max(0.0f, amount);
    if (dmg <= 0.0f || health <= 0.0f) return;
    rig.flashTimer = kDamageFlashTime;
}

void AIRobot::pollWorkerState() {
    const int32_t version = reader_.getVersion();
    if (version == lastVersion_ || version <= 0) return;
    lastVersion_ = version;

    targetPos_ = reader_.getAiPosition();
    targetYaw_ = reader_.getAiYaw();
    aimTarget_ = reader_.getAiTarget();

    // The firing flag is a one-tick pulse, so it is acted on exactly once per
    // shot, on the frame its snapshot arrives.
    if (reader_.getAiFiring() == shared::kFiringOn && health > 0.0f) {
        fire();
    }
}

void AIRobot::fire() {
    if (fireCallbacks_.empty()) return;

    const LaserShot shot{
        rig.muzzleWorld(true),
        rig.muzzleWorld(false),
        aimTarget_,
        this,
    };
    for (const auto& callback : fireCallbacks_) {
        callback(shot);
    }
}
