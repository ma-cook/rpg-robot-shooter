#include "ai/AIRobot.hpp"

#include "world/DebrisSystem.hpp"

namespace {
/** How quickly the rig eases toward the worker's position (higher = tighter). */
constexpr float kInterpRate = 10.0f;
/** How quickly the rig eases toward the worker's yaw. */
constexpr float kYawInterpRate = 12.0f;

/** Angular speed of the leg-swing sine wave while moving (rad/s). */
constexpr float kWalkCycleSpeed = 10.0f;
/** Per-frame rig movement below this counts as standing still. */
constexpr float kWalkMoveEpsilon = 0.001f;

/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
/** Chunks spawned when an arm shatters. */
constexpr int kArmDebrisCount = 8;
constexpr float kArmDebrisSize = 0.55f;
}  // namespace

AIRobot::AIRobot(shared::State& state, DamageSystem& damageSystem, DebrisSystem* debris)
    : reader_(state), writer_(state), worker_(state), debris_(debris) {
    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = yaw;
    health = kAiHealth;
    shield = maxShield = kAiShield;

    // Sectional health: torso keeps the AI's 80 HP; the rest matches the player.
    parts[static_cast<int>(RobotPart::Torso)] = {health, health, false};
    parts[static_cast<int>(RobotPart::Head)] = {robotVitals::kHeadHealth,
                                                robotVitals::kHeadHealth, false};
    for (const RobotPart part : {RobotPart::ArmL, RobotPart::ArmR}) {
        parts[static_cast<int>(part)] = {robotVitals::kArmHealth, robotVitals::kArmHealth, false};
    }
    for (const RobotPart part : {RobotPart::LegL, RobotPart::LegR}) {
        parts[static_cast<int>(part)] = {robotVitals::kLegHealth, robotVitals::kLegHealth, false};
    }

    // Seed the shared state with the spawn health: the worker treats
    // AI health <= 0 as dead, and the zero-initialized state would otherwise
    // make it skip hunting and firing from its very first tick.
    writer_.setAiHealth(health);
    publishedHealth_ = health;
    writer_.setAiSpeedScale(speedScale());
    publishedSpeedScale_ = speedScale();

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
    rig.pelvisYaw = rig.yaw;  // the AI's pelvis always stays in line with its body

    // 4. Aim: the AI always uses the hip-fire stance (no Shift key), with the
    //    forearms tracking the target point.
    const float dx = aimTarget_.x - rig.position.x;
    const float dz = aimTarget_.z - rig.position.z;
    const float dy = aimTarget_.y - kRobotShoulderHeight;
    const float pitch = std::atan2(dy, std::sqrt(dx * dx + dz * dz));
    rig.aimArms(pitch, 0.0f);

    // 5. Animate: legs swing while the interpolation is actually moving.
    const float moved = std::sqrt((rig.position.x - prevX) * (rig.position.x - prevX) +
                                  (rig.position.z - prevZ) * (rig.position.z - prevZ));
    if (moved > kWalkMoveEpsilon) {
        walkPhase_ += dt * kWalkCycleSpeed;
        rig.poseWalk(walkPhase_, dt);
    } else {
        rig.settleWalk(dt);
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

    // 8. Publish the leg-damage speed multiplier so the worker slows down.
    const float scale = speedScale();
    if (scale != publishedSpeedScale_) {
        publishedSpeedScale_ = scale;
        writer_.setAiSpeedScale(scale);
    }
}

void AIRobot::draw() const { rig.draw(); }

void AIRobot::takeDamage(float /*amount*/, const Vector3& /*hitPoint*/) {
    // Whole-body damage has already been applied by DamageSystem (torso-
    // mirrored health). This hook also runs with amount 0 when a shield
    // fully absorbed a hit, so it is purely flash/sync feedback.
    if (health > 0.0f) rig.flashTimer = kDamageFlashTime;
    parts[static_cast<int>(RobotPart::Torso)].health = health;
    if (health <= 0.0f) parts[static_cast<int>(RobotPart::Torso)].destroyed = true;
}

void AIRobot::takePartDamage(RobotPart part, float amount, const Vector3& /*hitPoint*/) {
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

float AIRobot::speedScale() const {
    const bool leftDead = parts[static_cast<int>(RobotPart::LegL)].destroyed;
    const bool rightDead = parts[static_cast<int>(RobotPart::LegR)].destroyed;
    if (leftDead && rightDead) return 0.0f;   // immobilized
    if (leftDead || rightDead) return 0.5f;   // half speed on one dead leg
    return 1.0f;
}

float AIRobot::totalPartsHealth() const {
    float total = 0.0f;
    for (const PartVitals& vital : parts) total += vital.health;
    return total;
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
        !parts[static_cast<int>(RobotPart::ArmL)].destroyed,
        !parts[static_cast<int>(RobotPart::ArmR)].destroyed,
    };
    for (const auto& callback : fireCallbacks_) {
        callback(shot);
    }
}
