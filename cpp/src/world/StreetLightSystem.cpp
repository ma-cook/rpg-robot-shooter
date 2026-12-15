#include "world/StreetLightSystem.hpp"

#include "world/LightingSystem.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr int kMaxStreetLights = 44;
constexpr float kSpacing = 35.0f;
constexpr float kPoleHeight = 6.4f;
constexpr float kPoleHalfWidth = 0.09f;
constexpr float kRoadOffset = 5.2f;
constexpr float kArmReach = 1.8f;
constexpr float kLampY = 6.2f;
constexpr float kDuplicateDistance = 10.0f;
constexpr float kBaseClearance = 0.8f;
constexpr float kHeadClearance = 2.8f;  // keep light pools off nearby facades
constexpr float kLightIntensity = 9.0f;
constexpr float kLightRadius = 22.0f;

constexpr Color kPoleColor = ColorHex(0x303740);
constexpr Color kPoleBaseColor = ColorHex(0x181b20);
constexpr Color kHousingColor = ColorHex(0x14171c);
constexpr Color kLensColor = ColorHex(0xffc56a);
}  // namespace

StreetLightSystem::StreetLightSystem(LightingSystem* lighting) : lighting_(lighting) {}

StreetLightSystem::~StreetLightSystem() {
    if (lighting_ == nullptr) return;
    for (int id : lightIds_) lighting_->unregisterPointLight(id);
}

void StreetLightSystem::init(const std::vector<Arena::RoadSegment>& roads,
                             const Arena* arena) {
    generateLights(roads, arena);
    ready_ = true;
    TraceLog(LOG_INFO, "STREETLIGHTS: Generated %zu lamp posts", lights_.size());
}

void StreetLightSystem::generateLights(const std::vector<Arena::RoadSegment>& roads,
                                       const Arena* arena) {
    if (lighting_ == nullptr) return;

    std::vector<StreetLight> candidates;
    candidates.reserve(static_cast<size_t>(kMaxStreetLights) * 2);

    const auto isDuplicate = [&](const Vector3& base) {
        for (const StreetLight& existing : candidates) {
            const float dx = existing.base.x - base.x;
            const float dz = existing.base.z - base.z;
            if (dx * dx + dz * dz <
                kDuplicateDistance * kDuplicateDistance) {
                return true;
            }
        }
        return false;
    };

    for (size_t roadIndex = 0; roadIndex < roads.size(); ++roadIndex) {
        const Arena::RoadSegment& road = roads[roadIndex];
        const bool alongX = road.half.x >= road.half.z;
        const float halfLength = alongX ? road.half.x : road.half.z;
        const float length = halfLength * 2.0f;
        if (length < kSpacing) continue;

        const float cosYaw = std::cos(road.yaw);
        const float sinYaw = std::sin(road.yaw);
        const Vector3 along = alongX ? Vector3{cosYaw, 0.0f, sinYaw}
                                     : Vector3{-sinYaw, 0.0f, cosYaw};
        const Vector3 lateral = alongX ? Vector3{-sinYaw, 0.0f, cosYaw}
                                       : Vector3{cosYaw, 0.0f, sinYaw};

        const int count = std::max(1, static_cast<int>(length / kSpacing));
        const float slotSpacing = length / static_cast<float>(count);
        for (int i = 0; i < count; ++i) {
            const float alongOffset = -halfLength + slotSpacing * (i + 0.5f);
            const int side = ((i + static_cast<int>(roadIndex)) % 2 == 0) ? -1 : 1;

            Vector3 base{
                road.center.x + along.x * alongOffset +
                    lateral.x * side * kRoadOffset,
                0.0f,
                road.center.z + along.z * alongOffset +
                    lateral.z * side * kRoadOffset,
            };

            if (arena != nullptr && arena->isBlockedXZ(base, kBaseClearance)) {
                // Try the opposite kerb before giving up on this spacing slot.
                base.x = road.center.x + along.x * alongOffset -
                         lateral.x * side * kRoadOffset;
                base.z = road.center.z + along.z * alongOffset -
                         lateral.z * side * kRoadOffset;
                if (arena->isBlockedXZ(base, kBaseClearance)) continue;
            }

            if (isDuplicate(base)) continue;

            const Vector3 towardRoad =
                side < 0 ? Vector3{-lateral.x, 0.0f, -lateral.z}
                         : Vector3{lateral.x, 0.0f, lateral.z};
            const Vector3 head{base.x + towardRoad.x * kArmReach, kLampY,
                               base.z + towardRoad.z * kArmReach};
            if (arena != nullptr && arena->isBlockedXZ(head, kHeadClearance)) continue;

            StreetLight light;
            light.base = base;
            light.head = head;
            light.towardRoad = towardRoad;
            light.yaw = std::atan2(towardRoad.x, towardRoad.z);
            light.lightId = -1;
            candidates.push_back(light);
        }
    }

    if (candidates.empty()) return;

    // Farthest-point selection spreads the fixed light budget over the whole
    // road network instead of exhausting it on the first few road segments.
    std::vector<int> selected;
    selected.reserve(static_cast<size_t>(kMaxStreetLights));
    std::vector<float> nearest(candidates.size(), std::numeric_limits<float>::max());

    size_t seedIndex = 0;
    float seedDistance = std::numeric_limits<float>::max();
    for (size_t i = 0; i < candidates.size(); ++i) {
        const float distance = candidates[i].base.x * candidates[i].base.x +
                               candidates[i].base.z * candidates[i].base.z;
        if (distance < seedDistance) {
            seedDistance = distance;
            seedIndex = i;
        }
    }

    const auto select = [&](size_t index) {
        selected.push_back(static_cast<int>(index));
        for (size_t i = 0; i < candidates.size(); ++i) {
            const float dx = candidates[i].base.x - candidates[index].base.x;
            const float dz = candidates[i].base.z - candidates[index].base.z;
            nearest[i] = std::min(nearest[i], dx * dx + dz * dz);
        }
    };

    if (kMaxStreetLights <= 0) return;
    select(seedIndex);
    while (static_cast<int>(selected.size()) < kMaxStreetLights &&
           selected.size() < candidates.size()) {
        size_t best = 0;
        float bestDistance = -1.0f;
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (nearest[i] > bestDistance) {
                bestDistance = nearest[i];
                best = i;
            }
        }
        select(best);
    }

    for (int index : selected) {
        StreetLight light = candidates[static_cast<size_t>(index)];
        const int lightId = lighting_->registerPointLight(
            Vector3{light.head.x, light.head.y - 0.3f, light.head.z},
            Vector3{1.0f, 0.78f, 0.46f}, kLightIntensity, kLightRadius, 0.12f,
            0.06f);
        if (lightId < 0) break;

        light.lightId = lightId;
        lights_.push_back(light);
        lightIds_.push_back(lightId);
    }
}

void StreetLightSystem::update(float dt) {
    (void)dt;
}

void StreetLightSystem::draw() const {
    if (!ready_ || lighting_ == nullptr) return;

    for (const StreetLight& light : lights_) {
        // Concrete foot and pole.
        lighting_->drawCube(
            Vector3{light.base.x, 0.12f, light.base.z},
            Vector3{0.55f, 0.24f, 0.55f}, kPoleBaseColor);
        lighting_->drawCube(
            Vector3{light.base.x, kPoleHeight * 0.5f, light.base.z},
            Vector3{kPoleHalfWidth * 2.0f, kPoleHeight, kPoleHalfWidth * 2.0f},
            kPoleColor);

        // Horizontal arm reaching over the road.
        lighting_->drawCube(
            Vector3{light.base.x + light.towardRoad.x * kArmReach * 0.5f, kLampY + 0.12f,
                    light.base.z + light.towardRoad.z * kArmReach * 0.5f},
            Vector3{0.11f, 0.11f, kArmReach}, kPoleColor, light.yaw);

        // Lamp housing and downward-facing emissive lens.
        lighting_->drawCube(light.head, Vector3{0.58f, 0.26f, 0.40f},
                            kHousingColor, light.yaw);
        lighting_->drawCube(
            Vector3{light.head.x, light.head.y - 0.15f, light.head.z},
            Vector3{0.46f, 0.05f, 0.30f}, kLensColor, light.yaw, true, 6.0f);
    }
}
