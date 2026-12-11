/**
 * AiWorker — the AI opponent's brain, running off the game thread.
 *
 * Port of src/workers/aiWorker.js onto a std::thread. The renderer hands this
 * worker the shared state; on a ~33ms tick it:
 *
 *   1. reads the player's position/health and the AI's health from the
 *      shared state,
 *   2. steers toward the player (approach from afar, back off when too
 *      close, orbit at standoff distance) while steering away from the
 *      arena boundary walls,
 *   3. takes a shot — raising the AI_FIRING flag — when the player is
 *      within range and the shot cooldown has elapsed,
 *   4. writes back its position, yaw, aim target point and firing flag as
 *      plain float fields, then publishes the batch with a monotonic release
 *      store on the VERSION counter.
 *
 * Ordering contract (same as the JS worker): every float field is written
 * BEFORE the version counter is bumped, so the game thread can treat a
 * changed version as "a complete, consistent snapshot has landed". No locks,
 * no allocation in the tick.
 */

#pragma once

#include <atomic>
#include <thread>

#include "common.hpp"
#include "core/SharedState.hpp"

class AiWorker {
public:
    // --- Tuning constants (identical to the JS worker) ------------------------
    static constexpr int kTickMs = 33;          // ~30Hz; the renderer interpolates
    static constexpr float kAiSpeed = 6.5f;     // slightly slower than the player's 8
    static constexpr float kStandoffDist = 12.0f;  // hunt until here, then orbit
    static constexpr float kTooCloseDist = 7.0f;   // closer than this: back away
    static constexpr float kFireRange = 45.0f;     // only shoot within this range
    static constexpr float kShotCooldown = 1.1f;   // seconds between AI shots
    static constexpr float kChestHeight = 2.0f;    // aim point above the player's feet
    static constexpr float kBoundSoft = 42.0f;     // soft bound ring (steer back)
    static constexpr float kBoundHard = 48.8f;     // hard clamp (inner wall - radius)
    static constexpr float kStrafeFlipTime = 3.0f; // seconds per orbit direction

    explicit AiWorker(shared::State& state);
    ~AiWorker();

    AiWorker(const AiWorker&) = delete;
    AiWorker& operator=(const AiWorker&) = delete;

    /** Spawn the thread and land an initial pose (JS: the 'init' message). */
    void start();

    /** Signal the thread to stop and join it (JS: 'stop' + terminate). */
    void stop();

private:
    void run();
    void tick();

    /** Publish a full snapshot, then bump the version counter (release). */
    void publish(float firing, const Vector3& playerPos);

    shared::State& state_;

    std::thread thread_;
    std::atomic<bool> running_{false};

    // AI kinematic state owned by this thread.
    Vector3 pos_{0.0f, 0.0f, 40.0f};  // spawns opposite the player's (0, 0, -40)
    float yaw_ = PI;                  // facing -Z, toward the player spawn
    float shotCooldown_ = 0.0f;
    float strafeTimer_ = 0.0f;
    int strafeDir_ = 1;
    int32_t version_ = 0;
};
