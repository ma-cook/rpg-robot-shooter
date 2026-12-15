/**
 * LightingSystem — Simple lighting using raylib's default shader.
 * 
 * Uses raylib's built-in default shader with basic directional light support.
 * Avoids custom shaders to prevent driver compatibility issues on older GPUs.
 */

#pragma once

#include "common.hpp"

class LightingSystem {
public:
    static constexpr int kMaxPointLights = 16;

    LightingSystem();
    ~LightingSystem();

    LightingSystem(const LightingSystem&) = delete;
    LightingSystem& operator=(const LightingSystem&) = delete;

    /**
     * Initialize the system: configure default shader lighting.
     * Must be called after OpenGL context is available.
     */
    void init();

    /**
     * Begin lighting frame: set default shader uniforms.
     */
    void beginLighting(const Camera3D& camera) const;

    /**
     * End lighting frame.
     */
    void endLighting() const;

    /**
     * Draw sky (simple gradient background).
     */
    void drawSky() const;

    /**
     * Register a building light fixture as a point light.
     * (Currently not supported with default shader - placeholder for future)
     */
    void registerPointLight(const Vector3& position, const Vector3& color = {1.0f, 0.91f, 0.63f},
                           float intensity = 0.8f, float radius = 8.0f);

    /**
     * Update dynamic light properties (flicker, etc).
     */
    void update(float dt);

    /** Directional light direction (world space, normalized). */
    void setDirLight(const Vector3& direction, const Vector3& color = {0.3f, 0.35f, 0.45f},
                     float intensity = 0.15f);

    /** Ambient light settings. */
    void setAmbient(const Vector3& color = {0.05f, 0.05f, 0.07f}, float intensity = 1.0f);

    /** Check if system is initialized. */
    bool isReady() const { return ready_; }

private:
    struct PointLight {
        Vector3 position;
        Vector3 color;
        float intensity;
        float radius;
        float flickerPhase;
        float flickerSpeed;
    };

    Shader defaultShader_;

    Vector3 dirLightDir_ = {-0.3f, -1.0f, -0.2f};
    Vector3 dirLightColor_ = {0.3f, 0.35f, 0.45f};
    float dirLightIntensity_ = 0.15f;

    Vector3 ambientColor_ = {0.05f, 0.05f, 0.07f};
    float ambientIntensity_ = 1.0f;

    std::vector<PointLight> pointLights_;
    float time_ = 0.0f;

    bool ready_ = false;
};