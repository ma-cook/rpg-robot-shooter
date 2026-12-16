/**
 * LightingSystem — PBR lighting with point light support.
 * 
 * Manages point lights from street lamps along roads (StreetLightSystem).
 * Building wall fixtures stay emissive geometry so their tiny light sources
 * cannot blow out nearby facade panels.
 *
 * Uses a custom PBR shader with a fixed point-light array. There is no
 * directional light and only a very dim ambient fill, so almost all
 * illumination comes from the street lamps.
 */

#pragma once

#include "common.hpp"

class LightingSystem {
public:
    static constexpr int kMaxPointLights = 64;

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
     * Begin lighting frame: bind PBR shader and set global uniforms. Lit world
     * cubes submitted after this call are batched by rlgl.
     */
    void beginLighting(const Camera3D& camera) const;

    /**
     * Flush the batched world pass and switch the shader to material-color
     * mode for robots, debris and beams.
     */
    void endWorldPass() const;

    /**
     * End lighting frame and restore raylib's default shader state.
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
     * Draw a lit box through the batched point-light path. Falls back to
     * raylib's default unlit cube only if shader initialization failed.
     * `pitch`/`roll` tilt the box (local->world order yaw(Y) · roll(Z) ·
     * pitch(X), matching geom::rayObb so visuals align with hit boxes).
     */
    void drawCube(const Vector3& center, const Vector3& size, Color color,
                  float yaw = 0.0f, bool emissive = false,
                  float emissiveIntensity = 1.0f, float pitch = 0.0f,
                  float roll = 0.0f) const;

    /**
     * Set physical material properties for the next drawing pass.
     */
    void setMaterial(float metallic = 0.0f, float roughness = 0.7f, float ao = 1.0f) const;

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

    Shader shader_;
    int nextLightId_ = 1;
    std::vector<PointLight> pointLights_;

    // Near-black night fill; point lights provide almost all illumination.
    Vector3 ambientColor_ = {0.012f, 0.015f, 0.025f};
    float ambientIntensity_ = 1.0f;

    bool ready_ = false;
};