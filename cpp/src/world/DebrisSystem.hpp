/**
 * DebrisSystem — tumbling rubble spawned when building pieces are destroyed.
 *
 * Port of src/world/DebrisSystem.js. Two spawn paths:
 *
 *   1. Automatic: a DamageSystem death listener watches for building pieces
 *      and, when one dies, spawns 4-8 smaller debris chunks inside the
 *      piece's world-space box (measured straight off the piece — no scene
 *      graph needed in the port).
 *
 *   2. Manual: spawnBurst(center, size, count) — for bulk crumble effects.
 *
 * Every chunk is registered as a DamageSystem entity with health 10, so two
 * 5-damage laser beams destroy it; its mesh is also a LaserSystem raycast
 * target automatically. update() integrates tumble +
 * gravity + ground bounces and despawns any chunk that a robot walks into.
 *
 * Rendering: one shared unit cube mesh drawn per chunk with a transform
 * matrix (position * rotation * scale), using one shared material per piece
 * type so rubble keeps the colour of the piece it came from.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "world/BuildingFactory.hpp"

class LightingSystem;

class DebrisSystem {
public:
    /** Vertical gravity acceleration (units/s^2) acting on debris. */
    static constexpr float kGravity = 22.0f;
    /** Seconds a chunk survives before it is cleaned up. */
    static constexpr float kChunkLifetime = 14.0f;
    /** Seconds of shrink-out before a chunk is removed at end of life. */
    static constexpr float kShrinkTime = 1.2f;
    /** Maximum live chunks — the oldest are evicted first to cap cost. */
    static constexpr int kMaxChunks = 150;
    /** Clamp for a single chunk's edge length. */
    static constexpr float kMinChunkSize = 0.14f;
    static constexpr float kMaxChunkSize = 0.85f;

    explicit DebrisSystem(DamageSystem& damageSystem);
    ~DebrisSystem();

    DebrisSystem(const DebrisSystem&) = delete;
    DebrisSystem& operator=(const DebrisSystem&) = delete;

    /**
     * Spawn the default 4-8 debris chunks inside a just-destroyed building
     * piece. Called from the piece-death listener.
     * @returns number of chunks spawned
     */
    int spawnFromPiece(const BuildingPiece& piece);

/**
 * Manual burst at a world-space point — used for crumble effects where a
 * whole chunk of building goes at once.
 * @param center burst center
 * @param size approximate edge length of the destroyed volume
 * @param count chunk count (0 = pick the default random 4-8)
 */
int spawnBurst(const Vector3& center, float size, int count = 0, PieceType type = PieceType::WallPanel);

    /**
     * Directional explosion burst that hurls tumbling debris chunks along `dir`
     * (used e.g. when the fortified basement blast doors explode inwards).
     */
    int spawnDirectionalBurst(const Vector3& center, const Vector3& dir, float speed,
                              float size, int count, PieceType type = PieceType::Pillar,
                              float floorY = 0.0f);

    /**
     * Advance debris physics and robot-contact despawning. Call once per
     * frame with every robot's feet position.
     */
    void update(float dt, const std::vector<Vector3>& robotPositions);

    /** Route chunk materials through the point-light shader. */
    void setShader(const Shader& shader);

    /** Draw every live chunk (optional view-frustum culling & GPU instancing). */
    void draw(const geom::Frustum* frustum = nullptr,
              const LightingSystem* lighting = nullptr) const;

    /** Live chunk count (diagnostics/tests). */
    [[nodiscard]] int chunkCount() const { return static_cast<int>(chunks_.size()); }

    /** Remove every chunk. */
    void clear();

    /** Distance from a robot position (feet) at which a chunk despawns. */
    void setDespawnRadius(float radius) { despawnRadius_ = radius; }

private:
    struct Chunk : Damageable {
        Vector3 position{};
        Vector3 velocity{};
        Vector3 spin{};       // euler angle rates (rad/s)
        Vector3 rotation{};   // current euler angles (rad)
        Vector3 scale{};      // per-axis scale of the unit cube
        float baseScale = 1.0f;
        float half = 0.1f;
        float boundRadius = 0.2f;
        float age = 0.0f;
        bool settled = false;
        PieceType type = PieceType::WallPanel;

        float rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const override;
        bool rayBounds(Vector3& minOut, Vector3& maxOut) const override;
        /** Chunk center for radial damage queries (rocket splash). */
        [[nodiscard]] Vector3 worldCenter() const override { return position; }
    };

    /**
     * DamageSystem death callbacks: building piece deaths spawn rubble;
     * chunk deaths (single laser shot) remove the chunk.
     */
    void onPieceDeath(Damageable& entity);
    void onChunkDeath(Damageable& entity);

    /** Random chunk count within [4, 8]. */
    [[nodiscard]] int randomChunkCount() const;

    /** Create one chunk entity at `position`. @returns true if spawned. */
    bool spawnChunk(const Vector3& position, float baseSize, PieceType type);

    /** Remove the chunk at `index` from the registry and the chunk list. */
    void removeChunkAt(size_t index);

    DamageSystem& damageSystem_;
    std::vector<std::unique_ptr<Chunk>> chunks_;
    float despawnRadius_ = 0.7f + 0.6f;  // ROBOT_RADIUS + 0.6
    int chunksPerPieceMin_ = 4;
    int chunksPerPieceMax_ = 8;

    /** Shared unit cube drawn for every chunk. */
    Mesh cubeMesh_{};
    /** Shared materials indexed by PieceType. */
    Material materials_[static_cast<int>(PieceType::Count)]{};
    Shader defaultShader_{};
    mutable std::vector<Matrix> instanceBuckets_[static_cast<int>(PieceType::Count)];
};
