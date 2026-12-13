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
 * takeDamage() is the visual hit response (red flash). The health decrement
 * itself is owned by DamageSystem::applyDamage, which calls this hook after
 * subtracting — so hits are never applied twice. The current health is
 * mirrored into the shared state on change so the worker sees its own death
 * on its next tick.
 */

#pragma once

#include <functional>

#include "ai/AiWorker.hpp"
#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/LaserShot.hpp"
#include "core/SharedState.hpp"
#include "robot/RobotFactory.hpp"

class AIRobot : public Damageable {
public:
    /** AI starting health. */
    static constexpr float kAiHealth = 80.0f;

    explicit AIRobot(shared::State& state, DamageSystem& damageSystem);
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

    /** Visual hit response (flash); health is owned by DamageSystem. */
    void takeDamage(float amount, const Vector3& hitPoint) override;

    /** Ray vs the rig's hit boxes (torso, head and articulated limbs). */
    [[nodiscard]] float rayHit(const Ray& ray, float maxDist) const override {
        return rig.rayHit(ray, maxDist);
    }

    RobotRig rig;
    Vector3 position{0.0f, 0.0f, 40.0f};  // north spawn (JS: mesh.position)
    float yaw = PI;                       // facing -Z toward the player spawn

private:
    /** Consume any new snapshot from the worker (may trigger onFire). */
    void pollWorkerState();

    /** Invoke the registered onFire callbacks with a LaserShot. */
    void fire();

    shared::Reader reader_;
    shared::Writer writer_;
    AiWorker worker_;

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
    std::vector<std::function<void(const LaserShot&)>> fireCallbacks_;
};
