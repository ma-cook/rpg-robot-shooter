/**
 * StreetLightSystem — places warm lamp posts along the arena road network.
 *
 * Each lamp is a physical pole with an arm, housing and emissive lens, plus a
 * point light registered with LightingSystem. The mesh does not float: the
 * point light sits just under the lamp head at the end of the pole arm.
 */

#pragma once

#include "common.hpp"
#include "math/Geom.hpp"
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

    /**
     * Radius light activation: every lamp within
     * LightingSystem::kStaticLightRadius of `cameraPos` gets a real point
     * light (refreshed every 0.25s; lamps stay active to radius * hysteresis
     * so boundary lamps do not pop). Poles always draw.
     */
    void update(float dt, const Vector3& cameraPos);

    /** Pre-bake static streetlight pole VAOs during match loading. */
    void prewarmDrawCaches() const { ensurePoleCache(); }

    /** Draw every pole, arm, housing and emissive lens (frustum & fog culled). */
    void draw(const geom::Frustum* frustum = nullptr,
              const Vector3* cameraPos = nullptr) const;

    [[nodiscard]] const std::vector<int>& lightIds() const { return lightIds_; }
    /** Number of placed lamp posts (flickering and steady). */
    [[nodiscard]] int lightCount() const { return static_cast<int>(lights_.size()); }
    /** Number of lamps currently registered with the lighting pool. */
    [[nodiscard]] int activeLampCount() const { return activeLampCount_; }
    /** Number of lamp posts assigned the occasional-flicker pattern. */
    [[nodiscard]] int flickeringLightCount() const;

private:
    struct StreetLight {
        Vector3 base{};
        Vector3 head{};
        Vector3 towardRoad{};
        float yaw = 0.0f;
        int lightId = -1;
        bool flickers = false;
        uint32_t flickerSeed = 0;
    };

    struct RankedLamp {
        float distance = 0.0f;
        StreetLight* lamp = nullptr;
    };
    struct PoleCell {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::unique_ptr<StaticCubeMeshCache> cache;
    };

    void generateLights(const std::vector<Arena::RoadSegment>& roads,
                        const Arena* arena);
    int registerLamp(const StreetLight& light);
    void ensurePoleCache() const;

    LightingSystem* lighting_;
    std::vector<StreetLight> lights_;
    std::vector<int> lightIds_;
    std::vector<RankedLamp> candidatesScratch_;
    mutable std::vector<PoleCell> poleCells_;
    mutable bool poleCacheBuilt_ = false;
    float lodRefreshTimer_ = 0.0f;
    int activeLampCount_ = 0;
    bool ready_ = false;
};
