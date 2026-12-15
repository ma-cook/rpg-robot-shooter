#include "ai/AIRobot.hpp"

#include "world/Arena.hpp"
#include "world/DebrisSystem.hpp"

namespace {
/** How quickly the upper body turns toward its aim point (rad/s blend). */
constexpr float kAimTurnRate = 12.0f;
/** How quickly the pelvis turns toward the movement direction. */
constexpr float kPelvisTurnRate = 10.0f;
/** Angular speed of the leg-swing sine wave while moving (rad/s). */
constexpr float kWalkCycleSpeed = 10.0f;
/** Per-frame movement below this counts as standing still. */
constexpr float kWalkMoveEpsilon = 0.001f;

/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
/** Chunks spawned when an arm shatters. */
constexpr int kArmDebrisCount = 8;
constexpr float kArmDebrisSize = 0.55f;

float wrapAngle(float angle) { return std::atan2(std::sin(angle), std::cos(angle)); }
}  // namespace

AIRobot::AIRobot(DamageSystem& damageSystem, DebrisSystem* debris)
    : debris_(debris), rig({}) {
    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = yaw;
    health = kAiHealth;
    shield = maxShield = kAiShield;

    // Sectional health: torso matches the player; the rest is shared.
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

void AIRobot::setWorld(const Arena* arena, TacticalMap* map) {
    arena_ = arena;
    tactics_.setMap(map);
}

void AIRobot::setSearchAnchor(const Vector3& position) {
    tactics_.setSearchAnchor(position);
}

void AIRobot::onFire(std::function<void(const LaserShot&)> callback) {
    if (callback) fireCallbacks_.push_back(std::move(callback));
}

void AIRobot::notifyHostileShot(const Vector3& shotPosition, int sourceTeam) {
    constexpr float kHearingRange = 120.0f;
    if (sourceTeam == teamId) return;
    if (Vector3Distance(shotPosition, position) <= kHearingRange) {
        tactics_.noteHostileShot(shotPosition);
    }
}

void AIRobot::update(float dt, const std::vector<AiTargetSnapshot>& targets) {
    if (dt <= 0.0f) return;

    const AiSelfSnapshot self{
        position,
        yaw,
        health,
        maxHealth,
        shield,
        maxShield,
        speedScale(),
        teamId,
        this,
    };
    const AiIntent intent = tactics_.update(dt, self, targets);
    applyIntent(intent, dt);
}

void AIRobot::applyIntent(const AiIntent& intent, float dt) {
    Vector3 move = Vector3{intent.moveDir.x, 0.0f, intent.moveDir.z};
    const float moveLength = Vector3Length(move);
    if (moveLength > 1e-5f) move = Vector3Scale(move, 1.0f / moveLength);
    else move = Vector3{};

    const Vector3 previous = position;
    if (speedScale() > 0.0f && Vector3LengthSqr(move) > 1e-6f) {
        position.x += move.x * kAiSpeed * speedScale() * dt;
        position.z += move.z * kAiSpeed * speedScale() * dt;
    }
    position.y = 0.0f;
    if (arena_) arena_->collide(position, kRobotRadius);

    aimTarget_ = intent.aimPoint;
    const Vector3 aimFlat = Vector3{aimTarget_.x - position.x, 0.0f, aimTarget_.z - position.z};
    if (Vector3LengthSqr(aimFlat) > 1e-6f) {
        const float desiredYaw = std::atan2(aimFlat.x, aimFlat.z);
        yaw += wrapAngle(desiredYaw - yaw) * (1.0f - std::exp(-kAimTurnRate * dt));
        yaw = wrapAngle(yaw);
    }

    float pelvisTarget = yaw;
    if (Vector3LengthSqr(move) > 1e-6f) {
        pelvisTarget = std::atan2(move.x, move.z);
    }
    pelvisYaw_ += wrapAngle(pelvisTarget - pelvisYaw_) * (1.0f - std::exp(-kPelvisTurnRate * dt));
    pelvisYaw_ = wrapAngle(pelvisYaw_);

    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = pelvisYaw_;

    const float horiz = std::sqrt(aimFlat.x * aimFlat.x + aimFlat.z * aimFlat.z);
    float pitch;
    if (horiz > 0.05f) {
        pitch = std::atan2(aimTarget_.y - kRobotShoulderHeight, horiz);
    } else {
        pitch = aimTarget_.y >= kRobotShoulderHeight ? RobotRig::kMaxArmPitch
                                                     : -RobotRig::kMaxArmPitch;
    }
    rig.aimArms(pitch, 0.0f);  // AI always uses the hip-fire stance (no Shift)

    const float moved = Vector3Distance(previous, position);
    if (moved > kWalkMoveEpsilon) {
        walkPhase_ += dt * kWalkCycleSpeed;
        rig.poseWalk(walkPhase_, dt);
    } else {
        rig.settleWalk(dt);
    }

    if (rig.flashTimer > 0.0f) rig.flashTimer = std::max(0.0f, rig.flashTimer - dt);
    if (rig.shieldFlashTimer > 0.0f) {
        rig.shieldFlashTimer = std::max(0.0f, rig.shieldFlashTimer - dt);
    }

    if (intent.fire && health > 0.0f) {
        fire();
    }
}

void AIRobot::draw() const { rig.draw(); }

void AIRobot::noteAllyBlockedShot() { tactics_.noteAllyBlockedShot(); }

void AIRobot::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    if (amount > 0.0f && health > 0.0f) rig.flashTimer = kDamageFlashTime;
    parts[static_cast<int>(RobotPart::Torso)].health = health;
    if (health <= 0.0f) parts[static_cast<int>(RobotPart::Torso)].destroyed = true;
}

void AIRobot::takeShieldDamage(float /*absorbed*/, const Vector3& /*hitPoint*/) {
    if (health > 0.0f) rig.shieldFlashTimer = kShieldFlashTime;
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
    if (leftDead && rightDead) return kRobotNoLegSpeedScale;
    if (leftDead || rightDead) return kRobotOneLegSpeedScale;
    return 1.0f;
}

float AIRobot::totalPartsHealth() const {
    float total = 0.0f;
    for (const PartVitals& vital : parts) total += vital.health;
    return total;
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

void AIRobot::drawDebug3D() const {
    const AiDebugInfo& info = debugInfo();

    const std::vector<Vector3>& path = debugPath();
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        DrawLine3D(Vector3Add(path[i], Vector3{0.0f, 0.12f, 0.0f}),
                   Vector3Add(path[i + 1], Vector3{0.0f, 0.12f, 0.0f}),
                   ColorHex(0xffd23f));
    }
    for (const Vector3& node : path) {
        DrawSphere(Vector3Add(node, Vector3{0.0f, 0.12f, 0.0f}), 0.12f, ColorHex(0xffd23f));
    }

    if (info.hasLastKnown) {
        DrawSphere(Vector3Add(info.lastKnown, Vector3{0.0f, 1.0f, 0.0f}), 0.35f,
                   ColorHex(0xff4d4d));
    }
    if (info.hasCover) {
        DrawSphere(Vector3Add(info.cover, Vector3{0.0f, 0.25f, 0.0f}), 0.32f,
                   ColorHex(0x4da3ff));
    }
    if (info.hasPeek) {
        DrawSphere(Vector3Add(info.peek, Vector3{0.0f, 0.25f, 0.0f}), 0.27f,
                   ColorHex(0x50d890));
    }
    if (info.hasFlank) {
        DrawSphere(Vector3Add(info.flank, Vector3{0.0f, 0.25f, 0.0f}), 0.30f,
                   ColorHex(0xd75cff));
    }
    if (info.evading) {
        DrawLine3D(Vector3Add(position, Vector3{0.0f, 0.2f, 0.0f}),
                   Vector3Add(aimTarget_, Vector3{0.0f, 0.0f, 0.0f}), ColorHex(0xff9b3d));
    }
}

void AIRobot::drawDebugHud() const {
    const AiDebugInfo& info = debugInfo();
    constexpr int kX = 16;
    constexpr int kY = 16;
    constexpr int kWidth = 330;
    constexpr int kHeight = 250;
    DrawRectangle(kX, kY, kWidth, kHeight, Color{0, 0, 0, 175});
    DrawRectangleLines(kX, kY, kWidth, kHeight, ColorHex(0xffd23f));

    int y = kY + 10;
    auto line = [&](const char* text, Color color = RAYWHITE) {
        DrawText(text, kX + 10, y, 14, color);
        y += 18;
    };

    line(TextFormat("AI TEAM %d: %s", teamId, aiStateName(info.state)),
         ColorHex(0xffd23f));
    line(TextFormat("target: %s%s   visible: %s", info.hasTarget ? "yes" : "no",
                    info.targetIsPlayer ? " (player)" : "", info.targetVisible ? "yes" : "no"));
    line(TextFormat("since seen: %.1fs   team: %d", info.timeSinceSeen, info.targetTeam));
    line(TextFormat("distance: %.1f   path: %d%s", info.distanceToTarget, info.pathNodes,
                    info.pathValid ? "" : " (direct)"));
    line(TextFormat("evading: %s   shot: %s", info.evading ? "yes" : "no",
                    info.shotBlocked ? "blocked" : "clear"),
         info.shotBlocked ? ColorHex(0xffb05c) : RAYWHITE);
    if (info.hasLastKnown) {
        line(TextFormat("last known: %.1f, %.1f", info.lastKnown.x, info.lastKnown.z));
    }
    if (info.hasCover) {
        line(TextFormat("cover: %.1f, %.1f", info.cover.x, info.cover.z), ColorHex(0x8ad8ff));
    }
    if (info.hasPeek) {
        line(TextFormat("peek: %.1f, %.1f", info.peek.x, info.peek.z), ColorHex(0x8affb0));
    }
    if (info.hasFlank) {
        line(TextFormat("flank: %.1f, %.1f", info.flank.x, info.flank.z), ColorHex(0xe7a0ff));
    }
    if (info.destination.x != 0.0f || info.destination.z != 0.0f) {
        line(TextFormat("dest: %.1f, %.1f", info.destination.x, info.destination.z));
    }
    line(TextFormat("shield: %.0f / %.0f", shield, maxShield));
}
