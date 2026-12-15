/**
 * StreetLightSystem — places warm lamp posts along the arena road network.
 *
 * Each lamp is a physical pole with an arm, housing and emissive lens, plus a
 * point light registered with LightingSystem. The mesh does not float: the
 * point light sits just under the lamp head at the end of the pole arm.
 */

#pragma once

#include "common.hpp"
#include "world/Arena.hpp"

class LightingSystem;

class StreetLightSystem {
public:
    explicit StreetLightSystem(LightingSystem* lighting);
    ~StreetLightSystem();

    StreetLightSystem(const StreetLightSystem&) = delete;
    StreetLightSystem& operator=(const StreetLightSystem&) = delete;

    /** Generate lamp posts along roads, skipping building footprints. */
    void init(const std::vector<Arena::RoadSegment>& roads, const Arena* arena = nullptr);

    /** Reserved for future per-lamp animation (lighting flickers itself). */
    void update(float dt);

    /** Draw every pole, arm, housing and emissive lens. */
    void draw() const;

    [[nodiscard]] const std::vector<int>& lightIds() const { return lightIds_; }

private:
    struct StreetLight {
        Vector3 base{};
        Vector3 head{};
        Vector3 towardRoad{};
        float yaw = 0.0f;
        int lightId = -1;
    };

    void generateLights(const std::vector<Arena::RoadSegment>& roads,
                        const Arena* arena);

    LightingSystem* lighting_;
    std::vector<StreetLight> lights_;
    std::vector<int> lightIds_;
    bool ready_ = false;
};
