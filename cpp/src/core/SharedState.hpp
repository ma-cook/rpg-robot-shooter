/**
 * SharedState — lock-free cross-thread game state.
 *
 * Port of src/core/SharedState.js. The whole state is one 64-byte struct
 * shared between the game thread and the AI worker thread (std::thread). The
 * layout matches the JS SharedArrayBuffer's SAB_LAYOUT field-for-field:
 *
 *   [0..3]   atomic<int32> version — monotonic AI data revision
 *   [4..59]  atomic<float> x 14 — game fields (order below)
 *   [60..63] atomic<float> aiSpeedScale — AI movement multiplier (leg damage)
 *
 * The AI worker writes its own outputs (position, yaw, health, firing flag,
 * target point) and bumps the version counter with a release store; the game
 * thread polls the version with an acquire load to know when a complete,
 * consistent AI snapshot has landed — no locks, no allocation in the loop.
 */

#pragma once

#include "common.hpp"

namespace shared {

/** Byte size of the shared state (matches the JS SAB_SIZE). */
constexpr int kStateSize = 64;

/** Sentinel stored in aiFiring while the AI is between shots. */
constexpr float kFiringOff = 0.0f;
/** Sentinel stored in aiFiring while the AI wants to fire. */
constexpr float kFiringOn = 1.0f;

/**
 * The shared state struct. Field order mirrors the JS SAB_LAYOUT exactly;
 * the static_asserts pin the layout so any accidental reordering fails the
 * build.
 */
struct State {
    std::atomic<int32_t> version{0};

    // Player inputs, written by the game thread.
    std::atomic<float> playerPosX{0.0f};
    std::atomic<float> playerPosY{0.0f};
    std::atomic<float> playerPosZ{0.0f};
    std::atomic<float> playerYaw{0.0f};
    std::atomic<float> playerHealth{100.0f};

    // AI outputs, written by the worker thread.
    std::atomic<float> aiPosX{0.0f};
    std::atomic<float> aiPosY{0.0f};
    std::atomic<float> aiPosZ{0.0f};
    std::atomic<float> aiYaw{0.0f};
    std::atomic<float> aiHealth{80.0f};
    std::atomic<float> aiFiring{kFiringOff};
    std::atomic<float> aiTargetX{0.0f};
    std::atomic<float> aiTargetY{0.0f};
    std::atomic<float> aiTargetZ{0.0f};

    // Formerly JS-layout padding, repurposed as the AI's movement speed
    // multiplier (1.0 healthy, 0.5 one leg destroyed, 0.0 immobilized).
    std::atomic<float> aiSpeedScale{1.0f};
};

static_assert(sizeof(State) == kStateSize, "shared state must stay 64 bytes");
static_assert(offsetof(State, playerPosX) == 4, "layout must match the JS SAB_LAYOUT");
static_assert(offsetof(State, aiTargetZ) == 56, "layout must match the JS SAB_LAYOUT");
static_assert(offsetof(State, aiSpeedScale) == 60, "speed scale must fill the pad slot");
static_assert(std::atomic<float>::is_always_lock_free, "float atomics must be lock-free");

/**
 * Writes game fields into the shared state. The version counter goes through
 * a release store so all plain field writes land before the bump.
 */
class Writer {
public:
    explicit Writer(State& state) : state_(state) {}

    void setVersion(int32_t value) {
        state_.version.store(value, std::memory_order_release);
    }

    void setPlayerPosition(const Vector3& v) {
        state_.playerPosX.store(v.x, std::memory_order_relaxed);
        state_.playerPosY.store(v.y, std::memory_order_relaxed);
        state_.playerPosZ.store(v.z, std::memory_order_relaxed);
    }

    void setPlayerYaw(float value) { state_.playerYaw.store(value, std::memory_order_relaxed); }
    void setPlayerHealth(float value) { state_.playerHealth.store(value, std::memory_order_relaxed); }

    void setAiPosition(const Vector3& v) {
        state_.aiPosX.store(v.x, std::memory_order_relaxed);
        state_.aiPosY.store(v.y, std::memory_order_relaxed);
        state_.aiPosZ.store(v.z, std::memory_order_relaxed);
    }

    void setAiYaw(float value) { state_.aiYaw.store(value, std::memory_order_relaxed); }
    void setAiHealth(float value) { state_.aiHealth.store(value, std::memory_order_relaxed); }

    /** value: kFiringOff (idle) or kFiringOn (wants to fire). */
    void setAiFiring(float value) { state_.aiFiring.store(value, std::memory_order_relaxed); }

    void setAiTarget(const Vector3& v) {
        state_.aiTargetX.store(v.x, std::memory_order_relaxed);
        state_.aiTargetY.store(v.y, std::memory_order_relaxed);
        state_.aiTargetZ.store(v.z, std::memory_order_relaxed);
    }

    /** Movement multiplier the worker applies (0..1; see State::aiSpeedScale). */
    void setAiSpeedScale(float value) {
        state_.aiSpeedScale.store(value, std::memory_order_relaxed);
    }

private:
    State& state_;
};

/**
 * Reads game fields from the shared state. The version counter goes through
 * an acquire load, so a changed version guarantees the whole snapshot is
 * visible.
 */
class Reader {
public:
    explicit Reader(const State& state) : state_(state) {}

    int32_t getVersion() const { return state_.version.load(std::memory_order_acquire); }

    Vector3 getPlayerPosition() const {
        return {state_.playerPosX.load(std::memory_order_relaxed),
                state_.playerPosY.load(std::memory_order_relaxed),
                state_.playerPosZ.load(std::memory_order_relaxed)};
    }

    float getPlayerYaw() const { return state_.playerYaw.load(std::memory_order_relaxed); }
    float getPlayerHealth() const { return state_.playerHealth.load(std::memory_order_relaxed); }

    Vector3 getAiPosition() const {
        return {state_.aiPosX.load(std::memory_order_relaxed),
                state_.aiPosY.load(std::memory_order_relaxed),
                state_.aiPosZ.load(std::memory_order_relaxed)};
    }

    float getAiYaw() const { return state_.aiYaw.load(std::memory_order_relaxed); }
    float getAiHealth() const { return state_.aiHealth.load(std::memory_order_relaxed); }

    /** Returns kFiringOff or kFiringOn. */
    float getAiFiring() const { return state_.aiFiring.load(std::memory_order_relaxed); }

    Vector3 getAiTarget() const {
        return {state_.aiTargetX.load(std::memory_order_relaxed),
                state_.aiTargetY.load(std::memory_order_relaxed),
                state_.aiTargetZ.load(std::memory_order_relaxed)};
    }

    float getAiSpeedScale() const {
        return state_.aiSpeedScale.load(std::memory_order_relaxed);
    }

private:
    const State& state_;
};

}  // namespace shared
