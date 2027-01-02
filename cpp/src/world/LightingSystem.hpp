/**
 * LightingSystem — PBR lighting with point light support.
 * 
 * Manages point lights from street lamps along roads (StreetLightSystem).
 * Building wall fixtures stay emissive geometry so their tiny light sources
 * cannot blow out nearby facade panels.
 *
 * Uses a custom PBR shader with a std140 uniform-block point-light array.
 * There is no directional light and only a very dim ambient fill, so almost
 * all illumination comes from the street lamps.
 */

#pragma once

#include "common.hpp"
#include "math/Geom.hpp"
#include "world/SurfaceTextures.hpp"

#include <algorithm>
#include <unordered_map>

class LightingSystem {
public:
    /**
     * Hard cap on the C++-side light arrays. The shader's light records live
     * in a std140 uniform block (a uniform buffer object), which bypasses the
     * MAX_FRAGMENT_UNIFORM_COMPONENTS ceiling that caps plain uniform arrays
     * (256 x 16 = 4096 components was the old wall). The actual
     * MAX_POINT_LIGHTS is measured from the GPU's MAX_UNIFORM_BLOCK_SIZE at
     * init (lightCapacity()) and the shader source is compiled to match — 64
     * bytes per light put 512 lights in the 32 KB blocks common on desktop
     * GPUs, and the GL 3.3 spec minimum of 16 KB still holds 256. A link
     * failure halves the request and retries; the failed program is never
     * accepted (that is what once rendered the map fullbright). The
     * per-fragment loop iterates every active light.
     */
    static constexpr int kMaxPointLightsHard = 512;
    /** Smallest capacity the runtime shader build will attempt. */
    static constexpr int kMinPointLights = 24;

    /**
     * Radius-based light activation: every light source - building fixtures,
     * street lamps and robot headlights alike - within kLightActivationRadius
     * of the player is active. No per-category budgets and no active-count
     * ceiling: the only limit is the GPU-measured shader capacity
     * (lightCapacity()), with nearest-first as pure overflow protection. If
     * the in-radius count still overflows a small GPU, reduce the number of
     * light sources placed in the scene instead. Lights stay active to
     * radius * kLightHysteresis so boundary lights do not pop.
     */
    static constexpr float kLightActivationRadius = 300.0f;
    static constexpr float kStaticLightRadius = kLightActivationRadius;
    static constexpr float kRobotLightRadius = kLightActivationRadius;
    static constexpr float kLightHysteresis = 1.15f;
    /** Slots held back for laser/rocket flashes (scaled down on tiny pools). */
    static constexpr int kFlashLightHeadroom = 16;

    /** Distance fog band (world units): clear at kFogStart, opaque at
     *  kFogEnd. The fog color is the black sky, so geometry at kFogEnd is
     *  fully invisible - draw culls use this as the draw-distance limit. */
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
     * Release process-wide cached shaders and surface textures once before CloseWindow().
     */
    static void releaseProcessCache();

    /** Hard cap on simultaneous real-time shadow-casting robot cone spotlights (3x3 atlas). */
    static constexpr int kMaxSpotShadows = 9;
    static constexpr int kSpotShadowAtlasSize = 1024;
    static constexpr int kSpotShadowTileSize = 340;  // 3 * 340 = 1020 <= 1024

    struct SpotShadowSlotInfo {
        int lightId = -1;
        Vector3 origin{};
        Vector3 direction{0.0f, 0.0f, 1.0f};
        float radius = 0.0f;
        geom::Frustum frustum{};
    };

    struct DirtyBounds {
        Vector3 min{};
        Vector3 max{};
    };

    /**
     * Begin the hardware depth-only spotlight shadow atlas pass before main 3D
     * rendering. Assigns persistent 3x3 atlas slots to up to kMaxSpotShadows
     * visible robot cone lights, marks only moved/dirty slots for refresh
     * (player/close lights at 60 Hz; AI lights staggered up to 2 per frame),
     * and binds the depth FBO ONLY when at least one slot needs re-rendering.
     * Targeted `dirtyBounds` only dirty overlapping shadow tiles (keeping valid
     * cached tiles reusable until their staggered refresh slot arrives!).
     */
    int beginShadowAtlasPass(const Camera3D& camera,
                             const geom::Frustum* camFrustum = nullptr,
                             bool skipOutdoorLights = false,
                             uint64_t worldRevision = 0u,
                             const DirtyBounds* dirtyBounds = nullptr,
                             int dirtyBoundsCount = 0,
                             bool forceAllDirty = false) const;

    /** Read back the frustum/origin/radius for an active shadow slot (0..count-1). */
    [[nodiscard]] const SpotShadowSlotInfo& shadowSlotInfo(int slotIndex) const {
        return spotShadowSlots_[slotIndex];
    }

    /** True while submitting occluders into a depth-only spotlight shadow tile. */
    [[nodiscard]] bool isShadowPass() const { return shadowPassActive_; }

    /** Active cull distance for the current pass (spotlight radius during shadows, kFogEnd otherwise). */
    [[nodiscard]] float activeCullRange(float pad = 16.0f) const {
        return shadowPassActive_ ? (activeShadowSlotRadius_ + 4.0f) : (kFogEnd + pad);
    }

    /** True if shadow slot `slotIndex` must be re-rendered this frame. */
    [[nodiscard]] bool shadowSlotNeedsRender(int slotIndex) const {
        return slotIndex >= 0 && slotIndex < kMaxSpotShadows &&
               spotShadowNeedsRender_[slotIndex];
    }

    /** Set viewport/scissor, clear tile depth & bind matrices for shadow slot `slotIndex`. */
    void beginShadowSlot(int slotIndex) const;

    /** Flush queued static VAOs and non-emissive dynamic cubes into the active shadow slot. */
    void flushShadowSlotMeshes() const;

    /** Finish the shadow atlas pass (no-op if no slots were rendered) & restore viewport. */
    void endShadowAtlasPass(int restoreViewportW, int restoreViewportH) const;

    /** True if the GPU depth FBO shadow atlas initialized cleanly. */
    [[nodiscard]] bool spotShadowsReady() const { return spotShadowReady_; }
    /** Number of robot cone lights assigned to shadow atlas slots this frame. */
    [[nodiscard]] int activeSpotShadowCount() const { return activeSpotShadowCount_; }
    /** Number of shadow tiles actually re-rendered this frame (<= activeSpotShadowCount). */
    [[nodiscard]] int lastRenderedShadowSlots() const { return lastRenderedShadowSlots_; }

    /**
     * Begin lighting frame: bind PBR shader and set global uniforms. Lit world
     * cubes submitted after this call are batched by rlgl. Pass an already
     * extracted `frustum` to avoid computing it twice per frame, and optional
     * `viewportWidth`/`viewportHeight` when rendering 3D to a scaled offscreen
     * RenderTexture2D so tiled light binning matches gl_FragCoord exactly.
     */
    void beginLighting(const Camera3D& camera,
                       const geom::Frustum* frustum = nullptr,
                       int viewportWidth = 0,
                       int viewportHeight = 0,
                       bool skipOutdoorLights = false) const;

    /**
     * Flush opaque static and dynamic world geometry while deferring additive
     * light orbs so the depth-tested sky dome can render in between (Early-Z).
     */
    void flushOpaqueWorldPass() const;

    /**
     * Flush any remaining world pass + additive orbs and switch the shader to
     * material-color mode for robots, debris and beams.
     */
    void endWorldPass() const;

    /**
     * End lighting frame and restore raylib's default shader state.
     */
    void endLighting() const;

    /**
     * Draw the procedural starry night sky dome (deep midnight sky gradient,
     * Milky Way dust band, twinkling multi-magnitude starfield, and night moon)
     * centered on `camera.position`. Call inside BeginMode3D() BEFORE world
     * geometry; renders behind all geometry with depth test/write disabled.
     */
    void drawSky(const Camera3D& camera) const;
    /** Legacy no-op overload kept for call-site compatibility. */
    void drawSky() const;

    /**
     * Register a point light source.
     * @param flickers true for the failing half of the city's lights: they stay
     *                 steady most of the time and buzz/drop out occasionally
     * @param flickerSeed deterministic phase/pattern seed for a flickering light
     * @param managed true for radius-activation lights (never evicted by
     *                combat-flash registrations)
     * @param reserved true for lights that may evict even other managed lights
     *                 when the pool is full (player headlight + viewmodel arm
     *                 light — they can never be starved)
     * @returns light ID for later removal, or -1 when even eviction fails
     */
    int registerPointLight(const Vector3& position, const Vector3& color = {1.0f, 0.91f, 0.63f},
                           float intensity = 0.8f, float radius = 8.0f,
                           bool flickers = false, uint32_t flickerSeed = 0,
                           bool managed = false, float lifetime = 0.0f,
                           bool reserved = false);

    /**
     * Register a cone spot light (robot headlights) sharing the point-light
     * pool. The cone shines from `position` along `direction` with a hot core
     * at acos(cosInner) easing out to acos(cosOuter).
     * @returns light ID, or -1 when even eviction fails
     */
    int registerSpotLight(const Vector3& position, const Vector3& direction,
                          const Vector3& color, float intensity, float radius,
                          float cosInner, float cosOuter, bool managed,
                          bool reserved = false, bool castsShadow = true);

    /**
     * Move/aim a registered light in place (headlights follow the look
     * direction every frame). Returns false when the id is unknown/inactive.
     */
    bool moveSpotLight(int lightId, const Vector3& position, const Vector3& direction);

    /** Dynamically adjust a registered point/spot light's intensity (e.g. alarm strobes). */
    bool setPointLightIntensity(int lightId, float intensity);

    /** Update an existing point light in place (avoids unregister+register hash thrash). */
    bool updatePointLight(int lightId, const Vector3& position, const Vector3& color,
                          float intensity, float radius);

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
     * Prewarm lazy GPU meshes, textures, and materials (static surface materials,
     * glow orbs, headlight cone, night sky dome, stars, and moon) during match
     * loading so exiting the basement ramp or switching areas never stalls.
     */
    void prewarmEffectsAssets() const;
    [[nodiscard]] bool effectsAssetsReady() const {
        return staticMaterialsReady_ && orbAssetsReady_ && coneAssetsReady_ && skyAssetsReady_;
    }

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

    /** Face bitmask constants for hidden-face culling during static mesh baking. */
    static constexpr uint8_t kFacePosZ = 1u << 0;
    static constexpr uint8_t kFaceNegZ = 1u << 1;
    static constexpr uint8_t kFacePosX = 1u << 2;
    static constexpr uint8_t kFaceNegX = 1u << 3;
    static constexpr uint8_t kFacePosY = 1u << 4;
    static constexpr uint8_t kFaceNegY = 1u << 5;
    static constexpr uint8_t kFaceAll = 0x3Fu;
    static constexpr uint8_t kFaceNoBottom = static_cast<uint8_t>(kFaceAll & ~kFaceNegY);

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
     * Masked variant of writeCubeVertices that emits ONLY faces whose bit is
     * set in `faceMask` (cutting buried/underground triangles by 35-50%).
     * @returns number of vertices written (4 * emitted face count).
     */
    static int writeCubeVerticesMasked(const Vector3& center, const Vector3& size,
                                       float yaw, float pitch, float roll, float tileSize,
                                       float taper, uint8_t faceMask,
                                       Vector3 outPos[kCubeVertexCount],
                                       Vector3 outNormal[kCubeVertexCount],
                                       Vector2 outUv[kCubeVertexCount]);

    /** World-space UV tile size shared by batched cubes and static mesh caches. */
    [[nodiscard]] static float tileSizeFor(SurfaceKind surface);

    /**
     * Draw a pre-baked world-space cube mesh (Building render cache) with the
     * same surface material/uniforms the batched world pass would use. The
     * mesh is drawn immediately (DrawMesh); queued batch cubes are unaffected.
     */
    void drawStaticCubeMesh(const Mesh& mesh, SurfaceKind surface) const;

    /**
     * Queue a pre-baked static cube mesh to be drawn grouped by SurfaceKind
     * in flushStaticCubeMeshes() (cutting redundant PBR/normal-map uniform and
     * texture rebinds from ~100+/frame down to <= 7/frame).
     */
    /** Queue a static baked mesh into near (foreground Early-Z) or far band. */
    void queueStaticCubeMesh(const Mesh& mesh, SurfaceKind surface,
                             bool farBand = false) const;

    /** Flush all queued static meshes grouped by SurfaceKind (in queue order per surface). */
    void flushStaticCubeMeshes() const;

    /** Bracket multiple drawInstancedMesh calls to share 1 shader/view/proj bind. */
    void beginInstancedBatch() const;
    void endInstancedBatch() const;

    /**
     * Draw `count` GPU-instanced copies of `mesh` using the shared tiled PBR
     * lighting shader (lighting_instanced.vs + lighting.fs + LightBlock/TileBlock)
     * via a persistent streaming instance VBO (zero per-call glGenBuffers/free).
     * When `useMaterialColor` is true, tints all instances by `tint` instead of
     * vertex color (used by DebrisSystem rubble chunks).
     */
    void drawInstancedMesh(const Mesh& mesh, SurfaceKind surface,
                           const Matrix* transforms, int count,
                           Color tint = WHITE,
                           bool useMaterialColor = false) const;

    /**
     * Switch lighting shader vertex-color mode:
     *   0 = material colDiffuse only,
     *   1 = world vertex color (+ alpha=0 emissive & macro breakup),
     *   2 = merged dynamic mesh vertex color * colDiffuse (robot rigs).
     */
    void setVertexColorMode(int mode) const;

    /** True if the GPU-instanced PBR shader compiled and bound its UBOs. */
    [[nodiscard]] bool instancedReady() const { return instancedReady_; }

    /**
     * Emissive wall-light: a bright additive glow sprite pinned to the wall
     * (a tight core quad plus a wider, dimmer halo quad sharing one radial
     * gradient texture). `normal` is the facade's outward direction: the
     * quads are aligned to the wall and depth-tested, so the glow can never
     * bleed through to the other side. Without a normal (zero vector) the
     * sprite billboards toward the camera. Unlit emissive via the world
     * pass's vertex-color path — call inside BeginMode3D before
     * endWorldPass. NOTE: does not set the blend mode itself — bracket a run
     * of these in BeginBlendMode(BLEND_ADDITIVE)/EndBlendMode() so a frame's
     * orbs cost one state flip instead of one per orb.
     */
    void drawLightOrb(const Vector3& position, float radius, bool oval,
                      const Vector3& normal = Vector3{0.0f, 0.0f, 0.0f}) const;

    /**
     * Queue a wall/roof light orb to be drawn in ONE consolidated additive
     * pass at endWorldPass() instead of flipping blend state per building.
     */
    void queueLightOrb(const Vector3& position, float radius, bool oval,
                       const Vector3& normal = Vector3{0.0f, 0.0f, 0.0f}) const;

    /**
     * Queue a team-colored distant visor glow orb to share the same single
     * additive pass at endWorldPass().
     */
    void queueVisorGlowOrb(const Vector3& position, float halfWidth, float halfHeight,
                           bool friendly) const;

    /**
     * Draw an emissive team-colored visor glow sprite (camera-facing or
     * normal-aligned) using the shared radial glow texture. Call inside
     * BeginBlendMode(BLEND_ADDITIVE) before endWorldPass().
     */
    void drawVisorGlowOrb(const Vector3& position, float halfWidth, float halfHeight,
                          bool friendly) const;

    /**
     * Draw a subtle translucent additive volumetric light cone for a robot
     * torch/headlight. Call after lighting.endLighting() inside BeginMode3D()
     * (uses unlit default shader + additive blending + depth-write disabled).
     */
    void drawVolumetricCone(const Vector3& origin, const Vector3& direction,
                            float length, float endRadius, Color color,
                            float opacity = 0.09f) const;

    /**
     * Set physical material properties for the next drawing pass.
     */
    void setMaterial(float metallic = 0.0f, float roughness = 0.7f, float ao = 1.0f) const;

    /**
     * Bind shiny machined-alloy PBR parameters and brushed-metal normal map
     * on texture slot 1 for robot rigs and salvage wreckage.
     */
    void bindRobotMetalMaterial(float metallic, float roughness, float ao = 1.0f,
                                float normalStrength = 0.50f) const;

    /** Disable normal-map perturbation on texture slot 1 after the robot pass. */
    void clearNormalMap() const;

    /**
     * Temporary ambient floor for the following draws (0 = the default
     * pitch-black night). Used by the first-person viewmodel so the arms can
     * never render pure black, even if the entire light pool failed — wrap
     * the viewmodel draw and restore to 0 afterwards.
     */
    void setAmbientFloor(float level) const;

    /** Check if system is initialized. */
    bool isReady() const { return ready_; }

    /** Get the PBR shader for external use (e.g., robots). */
    [[nodiscard]] const Shader& getShader() const { return shader_; }

    /** Runtime-generated & bundled CC0 surface textures and diagnostics. */
    [[nodiscard]] bool surfaceTexturesReady() const { return surfaceTextures_.isReady(); }
    [[nodiscard]] const SurfaceTextures& surfaceTextures() const { return surfaceTextures_; }
    [[nodiscard]] const Texture2D& robotMetalTexture() const {
        return surfaceTextures_.robotMetalTexture();
    }
    [[nodiscard]] const Texture2D& robotMetalNormalTexture() const {
        return surfaceTextures_.robotMetalNormalTexture();
    }
    [[nodiscard]] const Texture2D& weaponMetalTexture() const {
        return surfaceTextures_.weaponMetalTexture();
    }
    [[nodiscard]] const Texture2D& weaponMetalNormalTexture() const {
        return surfaceTextures_.weaponMetalNormalTexture();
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
    /** Active radius-activation lights (managed): fixtures, lamps, headlights. */
    [[nodiscard]] int managedLightCount() const;
    /**
     * Slots the radius activation may fill: the pool capacity minus the
     * combat-flash headroom (scaled down on tiny pools so the reserved
     * player lights always fit).
     */
    [[nodiscard]] int managedLightBudget() const;
    /**
     * Light array size the shader was compiled with (measured from the GPU's
     * uniform block budget at init; kMinPointLights..kMaxPointLightsHard).
     */
    [[nodiscard]] int lightCapacity() const { return lightCapacity_; }
    /** Lit cubes emitted since the last beginLighting (culling diagnostics). */
    [[nodiscard]] int cubesDrawn() const { return cubesDrawn_; }
    /** Lights uploaded last beginLighting (active minus frustum-culled). */
    [[nodiscard]] int uploadedLights() const { return uploadedLights_; }
    /** Highest light count assigned to any 16x12 screen tile this frame. */
    [[nodiscard]] int lastMaxLightsPerTile() const { return lastMaxLightsPerTile_; }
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
          bool managed = false;  // radius activation: never evicted by combat flashes
          bool reserved = false; // player headlight / viewmodel arm light: may evict
                                 // even other managed lights when the pool is full
          // Spot cone (headlights). spotCosOuter <= -1.5 = omni sentinel.
          Vector3 spotDirection{0.0f, 0.0f, 1.0f};
          float spotCosInner = 0.0f;
          float spotCosOuter = -2.0f;
          bool castsShadow = false;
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
    void flushQueuedOrbs() const;
    void emitCube(const PendingCube& cube) const;
    /** Lazily build the per-surface materials used by drawStaticCubeMesh. */
    void ensureStaticMaterials() const;
    /**
     * Compiles the lighting shader from its on-disk source with
     * MAX_POINT_LIGHTS rewritten to `capacity`, validating that the light
     * uniform block resolved at the expected std140 size and the core
     * uniforms are addressable (returns id 0 on any failure so the caller
     * can retry smaller — the default-shader fallback is never accepted).
     */
    Shader buildLightingShader(const char* vsPath, const char* fsPath,
                               int capacity) const;

    Shader shader_;
    Shader depthOnlyShader_{};
    bool depthOnlyReady_ = false;
    int depthMatModelLoc_ = -1;
    int depthMatViewLoc_ = -1;
    int depthMatProjLoc_ = -1;
    Shader instancedShader_{};
    bool instancedReady_ = false;
    unsigned int instancedVbo_ = 0;
    int instTransformLoc_ = -1;
    int instMatViewLoc_ = -1;
    int instMatProjLoc_ = -1;
    int instColDiffuseLoc_ = -1;
    int instViewPosLoc_ = -1;
    int instNumLightsLoc_ = -1;
    int instUseVertexColorLoc_ = -1;
    int instMetallicLoc_ = -1;
    int instRoughnessLoc_ = -1;
    int instAoLoc_ = -1;
    int instDiffuseMapLoc_ = -1;
    int instNormalMapLoc_ = -1;
    int instUseNormalMapLoc_ = -1;
    int instNormalStrengthLoc_ = -1;
    int instInvScreenSizeLoc_ = -1;
    int instUseTiledLightsLoc_ = -1;
    int instSpotShadowMapLoc_ = -1;
    int instUseSpotShadowsLoc_ = -1;
    int instSpotShadowTexelLoc_ = -1;
    mutable bool instancedBatchActive_ = false;
    mutable int instancedLastSurface_ = -1;
    mutable std::vector<float> instUploadScratch_;
    mutable Material instancedMaterials_[kSurfaceKindCount]{};
    mutable bool instancedMaterialsReady_ = false;
    void ensureInstancedMaterials() const;
    SurfaceTextures surfaceTextures_;
    int nextLightId_ = 1;
    std::vector<PointLight> pointLights_;
    /** O(1) id -> index lookup into pointLights_ (kept synced on swap-remove). */
    std::unordered_map<int, size_t> lightIndexById_;
    float time_ = 0.0f;
    /** Light count the shader was compiled with (set by init). */
    int lightCapacity_ = 64;

    // Zero ambient: point lights (street lamps, building fixtures) are the
    // only illumination — unlit geometry reads as pure silhouette.
    Vector3 ambientColor_ = {0.0f, 0.0f, 0.0f};
    float ambientIntensity_ = 1.0f;

    bool ready_ = false;

    // Cached uniform locations (resolved once; beginLighting uploads only).
    // Light records live in the LightBlock uniform buffer object — the whole
    // active prefix uploads with one glBufferSubData per frame.
    int viewPosLoc_ = -1;
    int numLightsLoc_ = -1;
    int useVertexColorLoc_ = -1;
    int matModelLoc_ = -1;
    int matViewLoc_ = -1;
    int matProjLoc_ = -1;
    int colDiffuseLoc_ = -1;
    int ambientLoc_ = -1;
    int ambientIntensityLoc_ = -1;
    int metallicLoc_ = -1;
    int roughnessLoc_ = -1;
    int aoLoc_ = -1;
    int diffuseMapLoc_ = -1;
    int normalMapLoc_ = -1;
    int useNormalMapLoc_ = -1;
    int normalStrengthLoc_ = -1;
    int fogColorLoc_ = -1;
    int fogStartLoc_ = -1;
    int fogEndLoc_ = -1;
    int invScreenSizeLoc_ = -1;
    int useTiledLightsLoc_ = -1;
    int spotShadowMapLoc_ = -1;
    int useSpotShadowsLoc_ = -1;
    int spotShadowTexelLoc_ = -1;
    mutable Vector3 lastCameraPos_{};  // drives farthest-first eviction
    /** Backing store for the std140 light block (capacity * 16 floats). */
    unsigned int lightUbo_ = 0;
    static constexpr unsigned int kLightBlockBinding = 0;
    /** Backing store for the 16x12 screen-space light tile UBO (16128 bytes). */
    unsigned int tileUbo_ = 0;
    bool tiledLightingReady_ = false;
    static constexpr unsigned int kTileBlockBinding = 1;
    /** Backing store + depth FBO atlas for real-time robot cone-light shadows. */
    unsigned int spotShadowUbo_ = 0;
    unsigned int spotShadowFbo_ = 0;
    unsigned int spotShadowTex_ = 0;
    unsigned int shadowDynVao_ = 0;
    unsigned int shadowDynVbo_ = 0;
    bool spotShadowReady_ = false;
    static constexpr unsigned int kSpotShadowBlockBinding = 2;
    mutable bool shadowPassActive_ = false;
    mutable float activeShadowSlotRadius_ = kFogEnd;
    mutable int activeSpotShadowCount_ = 0;
    mutable int lastRenderedShadowSlots_ = 0;
    mutable uint64_t shadowFrameCounter_ = 0u;
    mutable uint64_t lastShadowWorldRevision_ = 0u;
    struct CachedShadowTile {
        int lightId = -1;
        Vector3 origin{};
        Vector3 direction{0.0f, 0.0f, 1.0f};
        float radius = 0.0f;
        uint64_t lastRenderFrame = 0u;
        bool valid = false;
        bool dirty = false;
    };
    mutable CachedShadowTile cachedShadowTiles_[kMaxSpotShadows]{};
    mutable bool spotShadowNeedsRender_[kMaxSpotShadows]{};
    mutable SpotShadowSlotInfo spotShadowSlots_[kMaxSpotShadows]{};
    mutable Matrix spotShadowView_[kMaxSpotShadows]{};
    mutable Matrix spotShadowProj_[kMaxSpotShadows]{};
    mutable std::vector<float> spotShadowUploadScratch_;
    mutable std::vector<const Mesh*> shadowStaticMeshes_;
    mutable std::vector<PendingCube> pendingShadowCubes_;
    mutable std::vector<float> shadowDynVertsScratch_;
    static constexpr int kTileCols = 16;
    static constexpr int kTileRows = 12;
    static constexpr int kTileCount = kTileCols * kTileRows;
    static constexpr int kMaxLightsPerTile = 12;
    /** Per-frame scratch buffer for the packed light-block upload. */
    mutable std::vector<float> uploadScratch_;
    /** Per-frame scratch buffer for LightTileBlock (192 counts + 192*20 indices). */
    mutable std::vector<int> tileUploadScratch_;
    struct RankedLightRef {
        const PointLight* light = nullptr;
        Vector3 cullCenter{};
        float cullRadius = 0.0f;
        float sortKey = 0.0f;
        bool isSpot = false;
    };
    mutable std::vector<RankedLightRef> rankedLightsScratch_;
    mutable int lastMaxLightsPerTile_ = 0;
    mutable int cubesDrawn_ = 0;
    mutable int uploadedLights_ = 0;
    mutable int lastFlushedSurfaceGroups_ = 0;
    mutable int lastFlushedConcreteCubes_ = 0;
    mutable int lastFlushedMetalCubes_ = 0;
    /** Pre-bucketed immediate cubes by SurfaceKind (avoids multi-pass scan). */
    mutable std::vector<PendingCube> pendingBySurface_[kSurfaceKindCount];
    /** Pre-bucketed static baked meshes by SurfaceKind (drawn with 1 state bind/surface). */
    mutable std::vector<const Mesh*> queuedStaticMeshesNear_[kSurfaceKindCount];
    mutable std::vector<const Mesh*> queuedStaticMeshesFar_[kSurfaceKindCount];
    struct QueuedLightOrb {
        Vector3 position{};
        float radius = 0.0f;
        bool oval = false;
        Vector3 normal{};
    };
    struct QueuedVisorOrb {
        Vector3 position{};
        float halfW = 0.0f;
        float halfH = 0.0f;
        bool friendly = false;
    };
    mutable std::vector<QueuedLightOrb> queuedLightOrbs_;
    mutable std::vector<QueuedVisorOrb> queuedVisorOrbs_;
    /** Per-SurfaceKind materials for pre-baked static meshes (lazy). */
    mutable Material staticMaterials_[kSurfaceKindCount]{};
    mutable bool staticMaterialsReady_ = false;
    void bindSurfacePbrAndNormal(SurfaceKind surface) const;
    /** Shared emissive glow sprites (core + additive halo) for wall lights and visors. */
    mutable Mesh orbCoreMesh_{};
    mutable Mesh orbHaloMesh_{};
    mutable Mesh visorRedMesh_{};
    mutable Mesh visorBlueMesh_{};
    mutable Texture2D orbGlowTexture_{};
    mutable Material orbMaterial_{};
    mutable bool orbAssetsReady_ = false;
    void ensureOrbAssets() const;

    /** Shared gradient volumetric cone mesh for torch beam haze. */
    mutable Mesh coneMesh_{};
    mutable Material coneMaterial_{};
    mutable bool coneAssetsReady_ = false;
    void ensureConeAssets() const;

    /** Procedural starry night sky dome, twinkling stars, and moon (lazy). */
    mutable Mesh skyDomeMesh_{};
    mutable Mesh starSteadyMesh_{};
    mutable Mesh starTwinkleMesh_{};
    mutable Mesh moonMesh_{};
    mutable Material skyDomeMaterial_{};
    mutable Material starMaterial_{};
    mutable Material moonMaterial_{};
    mutable bool skyAssetsReady_ = false;
    void ensureSkyAssets() const;
  };

/**
 * Deferred GPU mesh unload queue & shared per-frame static mesh bake budget.
 *
 * Deleting obsolete static world VAOs synchronously during gameplay (e.g.
 * replacing a chunk or facility zone cache after a laser hit) can stall older
 * OpenGL drivers with bursts of 6-16 glDeleteVertexArrays calls in one frame.
 * Routing obsolete Mesh handles through `deferUnloadMesh` spreads VRAM frees
 * smoothly across subsequent frames (`flushDeferredMeshUnloads(2)` per frame),
 * while `flushAllDeferredMeshUnloads()` drains everything immediately during
 * match teardown / process shutdown.
 */
void deferUnloadMesh(Mesh& mesh);
int flushDeferredMeshUnloads(int maxCount = 2);
void flushAllDeferredMeshUnloads();
[[nodiscard]] size_t pendingDeferredMeshUnloadCount();

/** Reset the shared per-frame static mesh upload budget (called once per frame). */
void beginFrameMeshBakeBudget();
/**
 * Try to reserve one static mesh VAO upload slot for the current frame.
 * - Normal / scorch rebakes share 1 upload slot per frame across all world systems.
 * - Critical destruction rebakes (piece died / wall breached) may use up to 2
 *   slots per frame so freshly blown openings never visibly lag behind.
 */
bool tryConsumeFrameMeshBakeBudget(bool criticalDestruction = false);
[[nodiscard]] int frameMeshBakesConsumed();

/**
 * Baked world-space cube geometry shared by static-world render caches
 * (Building render cache, Arena ground cache). One mesh per SurfaceKind,
 * mirroring the batched world pass exactly. The destructor queues obsolete
 * GPU buffers for smoothed deferred unloading — flush before CloseWindow().
 */
struct StaticCubeMeshCache {
    Mesh meshes[kSurfaceKindCount]{};
    ~StaticCubeMeshCache();
};