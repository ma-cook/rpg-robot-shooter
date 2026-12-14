/**
 * AIRobot — the AI opponent, game-thread half.
 *
 * Port of src/ai/AIRobot.js. Pairs with AiWorker (the std::thread port of
 * aiWorker.js): the worker owns the AI's simulated state (hunt steering, fire
 * control) and publishes position/yaw/target/firing into the shared state
 * with a monotonic version counter. This class:
 *
 *   - spawns the worker,
 *   - update(dt) polls the version counter, and when new data has landed
 *     interpolates the rig toward the worker-written position/yaw, aims the
 *     arms at the worker-written target point, and animates the walk cycle
 *     from the observed movement,
 *   - when the worker raises the AI_FIRING flag (a one-tick pulse per shot),
 *     invokes every callback registered via onFire(). Callbacks receive a
 *     LaserShot — exactly the argument shape of LaserSystem::fire — so
 *     main.cpp can simply do `aiRobot.onFire([&](const LaserShot& s) {
 *     laserSystem.fire(s); })`.
 *
 * takeDamage() is the visual hit response (red flash). Sectional laser damage
 * goes through takePartDamage(): head, torso, both arms and both legs each
 * carry their own pool (torso keeps the AI's 80 HP). Destroying the torso or
 * the head destroys the robot — Damageable::health mirrors torso integrity
 * and is mirrored into the shared state so the worker sees its own death on
 * its next tick. Destroyed arms shatter into debris and stop firing; a
 * destroyed leg freezes and the AI's movement speed halves (both legs =
 * immobilized, published to the worker via aiSpeedScale). A robot-wide shield
 * absorbs damage before any section and recharges after 10s without damage.
 */

#pragma once

#include <functional>

#include "ai/AiWorker.hpp"
#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/LaserShot.hpp"
#include "core/SharedState.hpp"
#include "robot/RobotFactory.hpp"

class DebrisSystem;

class AIRobot : public Damageable {
public:
    /** AI torso (overall) starting health. */
    static constexpr float kAiHealth = 80.0f;
    /** Starting shield capacity (mirrors the AI's 80 torso health). */
    static constexpr float kAiShield = 80.0f;

    AIRobot(shared::State& state, DamageSystem& damageSystem, DebrisSystem* debris);
    ~AIRobot() override;

    /**
     * Register a callback fired whenever the worker pulses the AI_FIRING
     * flag. Returns the robot for chaining (JS: onFire(cb) returns this).
     */
    void onFire(std::function<void(const LaserShot&)> callback);

    /**
     * Advance the AI one frame: poll the worker's snapshot, interpolate the
     * rig toward it, aim the arms at the target point, animate the legs, and
     * fire the onFire callbacks when the worker raised its firing flag.
     */
    void update(float dt);

    /** Draw the rig. */
    void draw() const;

    /** Hit-feedback hook for whole-body damage and fully absorbed shield hits. */
    void takeDamage(float amount, const Vector3& hitPoint) override;

    /** Sectional damage hook: routes the post-shield hit into the section. */
    void takePartDamage(RobotPart part, float amount, const Vector3& hitPoint) override;

    /** Ray vs the rig's hit boxes (torso halves, head and articulated limbs). */
    [[nodiscard]] float rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const override {
        return rig.rayHit(ray, maxDist, partOut);
    }

    /**
     * Movement multiplier from leg damage: 1.0 healthy, 0.5 with one
     * destroyed leg, 0.0 when both are destroyed (immobilized).
     */
    [[nodiscard]] float speedScale() const;

    /** Aggregate remaining sectional health (HUD targeting bookkeeping). */
    [[nodiscard]] float totalPartsHealth() const;

    RobotRig rig;
    Vector3 position{0.0f, 0.0f, 40.0f};  // north spawn (JS: mesh.position)
    float yaw = PI;                       // facing -Z toward the player spawn
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};  // sectional health

private:
    /** Consume any new snapshot from the worker (may trigger onFire). */
    void pollWorkerState();

    /** Invoke the registered onFire callbacks with a LaserShot. */
    void fire();

    shared::Reader reader_;
    shared::Writer writer_;
    AiWorker worker_;
    DebrisSystem* debris_;

    // Latest worker-published state (interpolation targets).
    Vector3 targetPos_{0.0f, 0.0f, 40.0f};
    float targetYaw_ = PI;
    // The worker's first publish stores version 1; only trust versions > 0
    // so the zeroed pre-init state is never read as a snapshot.
    int32_t lastVersion_ = 0;
    Vector3 aimTarget_{0.0f, 2.0f, 0.0f};  // default chest aim height

    // Animation / damage / bookkeeping state.
    float walkPhase_ = 0.0f;
    float publishedHealth_ = kAiHealth;
    float publishedSpeedScale_ = 1.0f;
    std::vector<std::function<void(const LaserShot&)>> fireCallbacks_;
};
