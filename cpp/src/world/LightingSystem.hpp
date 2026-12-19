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
#include "world/SurfaceTextures.hpp"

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
     * @param flickers true for the failing half of the city's lights: they stay
     *                 steady most of the time and buzz/drop out occasionally
     * @param flickerSeed deterministic phase/pattern seed for a flickering light
     * @param managed true for LOD-managed lamps (never evicted by the pool)
     * @returns light ID for later removal, or -1 when even eviction fails
     */
    int registerPointLight(const Vector3& position, const Vector3& color = {1.0f, 0.91f, 0.63f},
                           float intensity = 0.8f, float radius = 8.0f,
                           bool flickers = false, uint32_t flickerSeed = 0,
                           bool managed = false);

    /**
     * Deterministic "occasional failure" brightness multiplier: 1.0 for long
     * stretches, with a short burst of rapid dim/off/bright steps every few
     * seconds. Pure function of (seed, time) so point lights, emissive lamp
     * lenses and smoke tests all agree without per-light state.
     */
    [[nodiscard]] static float flickerLevel(uint32_t seed, float time);

    /** Seconds elapsed since the lighting system started (drives flicker). */
    [[nodiscard]] float time() const { return time_; }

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
     * `pitch`/`roll` tilt the box (local->world order yaw(Y), roll(Z),
     * pitch(X), matching geom::rayObb so visuals align with hit boxes).
     */
    void drawCube(const Vector3& center, const Vector3& size, Color color,
                  float yaw = 0.0f, bool emissive = false,
                  float emissiveIntensity = 1.0f, float pitch = 0.0f,
                  float roll = 0.0f,
                  SurfaceKind surface = SurfaceKind::Default) const;

    /**
     * Set physical material properties for the next drawing pass.
     */
    void setMaterial(float metallic = 0.0f, float roughness = 0.7f, float ao = 1.0f) const;

    /** Check if system is initialized. */
    bool isReady() const { return ready_; }

    /** Get the PBR shader for external use (e.g., robots). */
    [[nodiscard]] const Shader& getShader() const { return shader_; }

    /** Runtime-generated surface detail textures and readiness diagnostics. */
    [[nodiscard]] bool surfaceTexturesReady() const { return surfaceTextures_.isReady(); }
    [[nodiscard]] const Texture2D& robotMetalTexture() const {
        return surfaceTextures_.robotMetalTexture();
    }
    [[nodiscard]] const Texture2D& pillarMetalTexture() const {
        return surfaceTextures_.pillarMetalTexture();
    }
    [[nodiscard]] const Texture2D& concreteTexture() const {
        return surfaceTextures_.concreteTexture();
    }

    /** Active (registered and alive) lights, lamp-managed + dynamic. */
    [[nodiscard]] int activeLightCount() const;
    /** Active lights that the eviction pool may replace (non-lamp). */
    [[nodiscard]] int dynamicLightCount() const;
    /** Lit cubes emitted since the last beginLighting (culling diagnostics). */
    [[nodiscard]] int cubesDrawn() const { return cubesDrawn_; }
    /** Non-empty surface groups and cube counts from the last world flush. */
    [[nodiscard]] int lastFlushedSurfaceGroups() const { return lastFlushedSurfaceGroups_; }
    [[nodiscard]] int lastFlushedConcreteCubes() const { return lastFlushedConcreteCubes_; }
    [[nodiscard]] int lastFlushedMetalCubes() const { return lastFlushedMetalCubes_; }

private:
    struct PointLight {
        Vector3 position;
        Vector3 color;
        float intensity;
        float radius;
        bool flickers = false;
        uint32_t flickerSeed = 0;
        float lifetime;        // 0 = infinite, >0 = time remaining
        bool active;
        int id;
        bool managed = false;  // lamp LOD pool: never evicted by registerPointLight
    };

    struct PendingCube {
        Vector3 center{};
        Vector3 size{};
        Color color{};
        float yaw = 0.0f;
        float pitch = 0.0f;
        float roll = 0.0f;
        SurfaceKind surface = SurfaceKind::Default;
    };

    void cacheUniformLocations();
    void flushWorldDraws() const;
    void emitCube(const PendingCube& cube) const;

    Shader shader_;
    SurfaceTextures surfaceTextures_;
    int nextLightId_ = 1;
    std::vector<PointLight> pointLights_;
    float time_ = 0.0f;

    // Near-black night fill; point lights provide almost all illumination.
    Vector3 ambientColor_ = {0.012f, 0.015f, 0.025f};
    float ambientIntensity_ = 1.0f;

    bool ready_ = false;

    // Cached uniform locations (resolved once; beginLighting uploads only).
    int lightLocs_[kMaxPointLights][6]{};
    int viewPosLoc_ = -1;
    int numLightsLoc_ = -1;
    int useVertexColorLoc_ = -1;
    int ambientLoc_ = -1;
    int ambientIntensityLoc_ = -1;
    int metallicLoc_ = -1;
    int roughnessLoc_ = -1;
    int aoLoc_ = -1;
    int diffuseMapLoc_ = -1;
    mutable Vector3 lastCameraPos_{};  // drives farthest-first eviction
    mutable int cubesDrawn_ = 0;
    mutable int lastFlushedSurfaceGroups_ = 0;
    mutable int lastFlushedConcreteCubes_ = 0;
    mutable int lastFlushedMetalCubes_ = 0;
    mutable std::vector<PendingCube> pendingCubes_;
};