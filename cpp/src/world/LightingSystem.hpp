/**
 * LightingSystem — PBR lighting with point light support.
 * 
 * Manages point lights from:
 *   - Building light fixtures (registered via BuildingFactory)
 *   - Street lights along roads (StreetLightSystem)
 *   - Active laser beams (LaserSystem)
 * 
 * Uses custom PBR shader with point light array (max 128 lights).
 * No directional light, minimal ambient - all illumination from point sources.
 */

#pragma once

#include "common.hpp"
#include "world/StreetLightSystem.hpp"

class LightingSystem {
public:
    static constexpr int kMaxPointLights = 512;

    LightingSystem();
    ~LightingSystem();

    LightingSystem(const LightingSystem&) = delete;
    LightingSystem& operator=(const LightingSystem&) = delete;

    /**
     * Initialize the system: load PBR shaders.
     * Must be called after OpenGL context is available.
     */
    void init();

    /**
     * Begin lighting frame: bind PBR shader and set global uniforms.
     */
    void beginLighting(const Camera3D& camera) const;

    /**
     * End lighting frame.
     */
    void endLighting() const;

    /**
     * Draw sky (simple gradient background).
     * Now a no-op - sky is drawn via ClearBackground in main.
     */
    void drawSky() const;

    /**
     * Register a point light source.
     * @returns light ID for later removal, or -1 if at capacity
     */
    int registerPointLight(const Vector3& position, const Vector3& color = {1.0f, 0.91f, 0.63f},
                           float intensity = 0.8f, float radius = 8.0f,
                           float flickerSpeed = 0.5f, float flickerAmount = 0.15f);

    /**
     * Unregister a point light by ID.
     */
    void unregisterPointLight(int lightId);

    /**
     * Update dynamic light properties (flicker, laser light lifetime).
     */
    void update(float dt);

    /**
     * Set material properties for the next draw call.
     */
    void setMaterial(const Vector3& albedo, float metallic = 0.0f, float roughness = 0.8f, float ao = 1.0f) const;

    /**
     * Set emissive properties (for lasers, windows, etc).
     */
    void setEmissive(bool enabled, const Vector3& color = {1.0f, 1.0f, 1.0f}, float intensity = 1.0f) const;

    /** Check if system is initialized. */
    bool isReady() const { return ready_; }

    /** Get the PBR shader for external use (e.g., robots). */
    [[nodiscard]] const Shader& getShader() const { return shader_; }

private:
    struct PointLight {
        Vector3 position;
        Vector3 color;
        float intensity;
        float radius;
        float flickerPhase;
        float flickerSpeed;
        float flickerAmount;
        float lifetime;        // 0 = infinite, >0 = time remaining
        bool active;
        int id;
    };

    void setupShaderUniforms(const Camera3D& camera) const;

    Shader shader_;
    int nextLightId_ = 1;
    std::vector<PointLight> pointLights_;

    // Minimal ambient (no directional light)
    Vector3 ambientColor_ = {0.02f, 0.02f, 0.03f};
    float ambientIntensity_ = 0.5f;

    bool ready_ = false;
};