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

    /** Distance fog band (world units): clear at kFogStart, opaque at
     *  kFogEnd. The fog color is the black sky, so geometry at kFogEnd is
     *  fully invisible — draw culls use this as the draw-distance limit. */
    static constexpr float kFogStart = 60.0f;
    static constexpr float kFogEnd = 300.0f;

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
                           bool managed = false, float lifetime = 0.0f);

    /**
     * Register a cone spot light (robot headlights) sharing the point-light
     * pool. The cone shines from `position` along `direction` with a hot core
     * at acos(cosInner) easing out to acos(cosOuter).
     * @returns light ID, or -1 when even eviction fails
     */
    int registerSpotLight(const Vector3& position, const Vector3& direction,
                          const Vector3& color, float intensity, float radius,
                          float cosInner, float cosOuter, bool managed);

    /**
     * Move/aim a registered light in place (headlights follow the look
     * direction every frame). Returns false when the id is unknown/inactive.
     */
    bool moveSpotLight(int lightId, const Vector3& position, const Vector3& direction);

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
                  SurfaceKind surface = SurfaceKind::Default,
                  float taper = 1.0f) const;

    /** Vertices written by writeCubeVertices (6 quads, one per cube face). */
    static constexpr int kCubeVertexCount = 24;

    /**
     * Generate the 24 vertices of one oriented cube exactly as the world pass
     * renders it (world-space UVs tiled by `tileSize`, local->world order
     * yaw(Y) * roll(Z) * pitch(X)). `taper` scales the top face inward (1.0 =
     * square). Shared by the batched immediate path and the static render
     * cache so baked geometry stays identical.
     */
    static void writeCubeVertices(const Vector3& center, const Vector3& size,
                                  float yaw, float pitch, float roll, float tileSize,
                                  float taper, Vector3 outPos[kCubeVertexCount],
                                  Vector3 outNormal[kCubeVertexCount],
                                  Vector2 outUv[kCubeVertexCount]);

    /**
     * Draw a pre-baked world-space cube mesh (Building render cache) with the
     * same surface material/uniforms the batched world pass would use. The
     * mesh is drawn immediately (DrawMesh); queued batch cubes are unaffected.
     */
    void drawStaticCubeMesh(const Mesh& mesh, SurfaceKind surface) const;

    /**
     * Emissive wall-light: a bright additive glow sprite pinned to the wall
     * (a tight core quad plus a wider, dimmer halo quad sharing one radial
     * gradient texture). `normal` is the facade's outward direction: the
     * quads are aligned to the wall and depth-tested, so the glow can never
     * bleed through to the other side. Without a normal (zero vector) the
     * sprite billboards toward the camera. Unlit emissive via the world
     * pass's vertex-color path — call inside BeginMode3D before
     * endWorldPass.
     */
    void drawLightOrb(const Vector3& position, float radius, bool oval,
                      const Vector3& normal = Vector3{0.0f, 0.0f, 0.0f}) const;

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
          // Spot cone (headlights). spotCosOuter <= -1.5 = omni sentinel.
          Vector3 spotDirection{0.0f, 0.0f, 1.0f};
          float spotCosInner = 0.0f;
          float spotCosOuter = -2.0f;
      };

    struct PendingCube {
        Vector3 center{};
        Vector3 size{};
        Color color{};
        float yaw = 0.0f;
        float pitch = 0.0f;
        float roll = 0.0f;
        SurfaceKind surface = SurfaceKind::Default;
        float taper = 1.0f;  // top-face scale (1.0 = square box)
    };

    void cacheUniformLocations();
    void flushWorldDraws() const;
    void emitCube(const PendingCube& cube) const;
    /** Lazily build the per-surface materials used by drawStaticCubeMesh. */
    void ensureStaticMaterials() const;

    Shader shader_;
    SurfaceTextures surfaceTextures_;
    int nextLightId_ = 1;
    std::vector<PointLight> pointLights_;
    float time_ = 0.0f;

    // Zero ambient: point lights (street lamps, building fixtures) are the
    // only illumination — unlit geometry reads as pure silhouette.
    Vector3 ambientColor_ = {0.0f, 0.0f, 0.0f};
    float ambientIntensity_ = 1.0f;

    bool ready_ = false;

    // Cached uniform locations (resolved once; beginLighting uploads only).
    // Slots: 0 position, 1 color, 2 intensity, 3 radius, 4 flicker, 5 active,
    // 6 spotDirection, 7 spotCosInner, 8 spotCosOuter.
    int lightLocs_[kMaxPointLights][9]{};
    int viewPosLoc_ = -1;
    int numLightsLoc_ = -1;
    int useVertexColorLoc_ = -1;
    int ambientLoc_ = -1;
    int ambientIntensityLoc_ = -1;
    int metallicLoc_ = -1;
    int roughnessLoc_ = -1;
    int aoLoc_ = -1;
    int diffuseMapLoc_ = -1;
    int fogColorLoc_ = -1;
    int fogStartLoc_ = -1;
    int fogEndLoc_ = -1;
    mutable Vector3 lastCameraPos_{};  // drives farthest-first eviction
    mutable int cubesDrawn_ = 0;
    mutable int lastFlushedSurfaceGroups_ = 0;
    mutable int lastFlushedConcreteCubes_ = 0;
    mutable int lastFlushedMetalCubes_ = 0;
    mutable std::vector<PendingCube> pendingCubes_;
    /** Per-SurfaceKind materials for pre-baked static meshes (lazy). */
    mutable Material staticMaterials_[3]{};
    mutable bool staticMaterialsReady_ = false;
    /** Shared emissive glow sprites (core + additive halo) for wall lights. */
    mutable Mesh orbCoreMesh_{};
    mutable Mesh orbHaloMesh_{};
    mutable Texture2D orbGlowTexture_{};
    mutable Material orbMaterial_{};
    mutable bool orbAssetsReady_ = false;
    void ensureOrbAssets() const;
  };

/**
 * Baked world-space cube geometry shared by static-world render caches
 * (Building render cache, Arena ground cache). One mesh per SurfaceKind,
 * mirroring the batched world pass exactly. The destructor frees the GPU
 * buffers — build/destroy only while the GL context is live.
 */
struct StaticCubeMeshCache {
    Mesh meshes[3]{};  // [SurfaceKind] Default / Concrete / Metal
    ~StaticCubeMeshCache();
};