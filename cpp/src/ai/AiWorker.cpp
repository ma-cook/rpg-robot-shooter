#include "ai/AiWorker.hpp"

#include <chrono>

namespace {
float clampf(float v, float min, float max) { return std::max(min, std::min(max, v)); }
}  // namespace

AiWorker::AiWorker(shared::State& state) : state_(state) {}

AiWorker::~AiWorker() { stop(); }

void AiWorker::start() {
    if (running_.exchange(true)) return;
    // Land an initial pose so the renderer has something to show before the
    // first tick (JS: publish(AI_FIRING_OFF) inside the 'init' handler).
    publish(shared::kFiringOff, Vector3{0.0f, 0.0f, -40.0f});
    thread_ = std::thread(&AiWorker::run, this);
}

void AiWorker::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

void AiWorker::run() {
    using clock = std::chrono::steady_clock;
    auto next = clock::now();
    while (running_.load(std::memory_order_relaxed)) {
        next += std::chrono::milliseconds(kTickMs);
        tick();
        std::this_thread::sleep_until(next);
    }
}

void AiWorker::tick() {
    // 1. Read the world from the shared state.
    const shared::Reader reader(state_);
    const Vector3 playerPos = reader.getPlayerPosition();
    const float playerHealth = reader.getPlayerHealth();
    const float aiHealth = reader.getAiHealth();
    // Leg damage slows the AI down (1.0 healthy, 0.5 one dead leg, 0 both).
    const float speedScale = reader.getAiSpeedScale();

    const bool playerDead = playerHealth <= 0.0f;
    const bool aiDead = aiHealth <= 0.0f;

    // Real dt from the previous tick, clamped after long jank so the bot
    // never teleports. (The JS worker measures across ticks; the fixed
    // ~33ms cadence here makes kTickMs/1000 the steady-state dt.)
    const float dt = static_cast<float>(kTickMs) / 1000.0f;

    // 2. Hunt steering: move toward the player, hold standoff, avoid bounds.
    if (!aiDead && !playerDead) {
        float dx = playerPos.x - pos_.x;
        float dz = playerPos.z - pos_.z;
        const float dist = std::max(std::sqrt(dx * dx + dz * dz), 1e-6f);
        dx /= dist;
        dz /= dist;

        float moveX;
        float moveZ;
        if (dist > kStandoffDist) {
            // Hunt: close the distance.
            moveX = dx;
            moveZ = dz;
        } else if (dist < kTooCloseDist) {
            // Too close: back off to keep the guns on target.
            moveX = -dx;
            moveZ = -dz;
        } else {
            // At standoff: strafe sideways around the player.
            strafeTimer_ += dt;
            if (strafeTimer_ >= kStrafeFlipTime) {
                strafeTimer_ = 0.0f;
                strafeDir_ = -strafeDir_;
            }
            moveX = -dz * static_cast<float>(strafeDir_);  // perpendicular to line of sight
            moveZ = dx * static_cast<float>(strafeDir_);
        }

        // Bounds avoidance: inside the soft ring, the inward push wins outright.
        if (pos_.x > kBoundSoft) moveX = -1.0f;
        else if (pos_.x < -kBoundSoft) moveX = 1.0f;
        if (pos_.z > kBoundSoft) moveZ = -1.0f;
        else if (pos_.z < -kBoundSoft) moveZ = 1.0f;

        pos_.x = clampf(pos_.x + moveX * kAiSpeed * speedScale * dt, -kBoundHard, kBoundHard);
        pos_.z = clampf(pos_.z + moveZ * kAiSpeed * speedScale * dt, -kBoundHard, kBoundHard);
        pos_.y = 0.0f;  // ground robot
    }

    // 3. Fire control: shoot while the player is in range and the gun is ready.
    shotCooldown_ -= dt;
    float firing = shared::kFiringOff;
    if (!aiDead && !playerDead && shotCooldown_ <= 0.0f) {
        const float distToPlayer =
            std::sqrt((playerPos.x - pos_.x) * (playerPos.x - pos_.x) +
                      (playerPos.z - pos_.z) * (playerPos.z - pos_.z));
        if (distToPlayer <= kFireRange) {
            firing = shared::kFiringOn;  // one-tick pulse; AIRobot edge-detects this
            shotCooldown_ = kShotCooldown;
        }
    }

    // 4. Aim: face the player, target point at its chest.
    yaw_ = std::atan2(playerPos.x - pos_.x, playerPos.z - pos_.z);

    // 5. Publish the whole snapshot, then bump the version counter last.
    publish(firing, playerPos);
}

void AiWorker::publish(float firing, const Vector3& playerPos) {
    shared::Writer writer(state_);
    writer.setAiPosition(pos_);
    writer.setAiYaw(yaw_);
    writer.setAiFiring(firing);
    writer.setAiTarget(Vector3{playerPos.x, playerPos.y + kChestHeight, playerPos.z});
    writer.setVersion(++version_);  // release store: everything above lands first
}
