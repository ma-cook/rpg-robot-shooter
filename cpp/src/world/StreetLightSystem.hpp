/**
 * StreetLightSystem — generates and manages street lights along roads.
 * 
 * Generates street lights along the arena's road network with regular spacing.
 * Each street light is a point light registered with the LightingSystem.
 * Includes a simple pole mesh for visual representation.
 */

#pragma once

#include "common.hpp"
#include "world/Arena.hpp"

class LightingSystem;

class StreetLightSystem {
public:
    StreetLightSystem(LightingSystem* lighting);
    ~StreetLightSystem();

    StreetLightSystem(const StreetLightSystem&) = delete;
    StreetLightSystem& operator=(const StreetLightSystem&) = delete;

    /**
     * Initialize the system: generate street lights along roads and create meshes.
     * Must be called after OpenGL context is available.
     */
    void init(const std::vector<Arena::RoadSegment>& roads);

    /**
     * Update dynamic properties (light flicker).
     * Called by LightingSystem::update() or directly.
     */
    void update(float dt);

    /**
     * Draw street light poles (visual only, lighting handled by LightingSystem).
     */
    void draw(const LightingSystem* lighting = nullptr) const;

    /**
     * Get the list of registered light IDs for cleanup.
     */
    [[nodiscard]] const std::vector<int>& lightIds() const { return lightIds_; }

private:
    struct StreetLight {
        Vector3 position;
        int lightId;
        float flickerPhase;
        float flickerSpeed;
    };

    void generateLights(const std::vector<Arena::RoadSegment>& roads);
    void createPoleMesh();

    LightingSystem* lighting_;
    std::vector<StreetLight> lights_;
    std::vector<int> lightIds_;
    Mesh poleMesh_;
    Mesh fixtureMesh_;
    Material poleMaterial_;
    Material fixtureMaterial_;
    bool ready_ = false;
};