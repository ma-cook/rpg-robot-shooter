#include "world/DebrisSystem.hpp"

#include "math/Geom.hpp"

#include <algorithm>

namespace {
/** Inclusive [min, max] chunk count per destroyed piece (JS default). */
constexpr int kChunksPerPieceMin = 4;
constexpr int kChunksPerPieceMax = 8;

float rand01() {
    return static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
}

float randRange(float amplitude) {  // [-amplitude, +amplitude]
    return (rand01() - 0.5f) * 2.0f * amplitude;
}
}  // namespace

// --- Chunk ---------------------------------------------------------------------

float DebrisSystem::Chunk::rayHit(const Ray& ray, float maxDist, RobotPart* /*partOut*/) const {
    if (health <= 0.0f) return -1.0f;
    // Inverse-rotate the ray into the chunk's local space, then slab-test the
    // unit box scaled to the chunk's full extents.
    const Quaternion q = QuaternionFromEuler(rotation.x, rotation.y, rotation.z);
    const Quaternion qInv = QuaternionInvert(q);
    const Vector3 rel = Vector3Subtract(ray.position, position);
    const Vector3 localOrigin = Vector3RotateByQuaternion(rel, qInv);
    const Vector3 localDir = Vector3RotateByQuaternion(ray.direction, qInv);
    const Vector3 halfLocal = Vector3Scale(scale, 0.5f);
    return geom::rayAabb(localOrigin, localDir, Vector3Negate(halfLocal), halfLocal, maxDist);
}

bool DebrisSystem::Chunk::rayBounds(Vector3& minOut, Vector3& maxOut) const {
    // Conservative sphere bound: rotation-independent, and chunks are small,
    // so the slack costs little broadphase precision.
    const float radius = 0.5f * Vector3Length(scale);
    minOut = Vector3Subtract(position, Vector3{radius, radius, radius});
    maxOut = Vector3Add(position, Vector3{radius, radius, radius});
    return true;
}

// --- Lifecycle -------------------------------------------------------------------

DebrisSystem::DebrisSystem(DamageSystem& damageSystem) : damageSystem_(damageSystem) {
    cubeMesh_ = GenMeshCube(1.0f, 1.0f, 1.0f);
    for (int i = 0; i < static_cast<int>(PieceType::Count); i++) {
        materials_[i] = LoadMaterialDefault();
        materials_[i].maps[MATERIAL_MAP_DIFFUSE].color =
            pieceColor(static_cast<PieceType>(i));
    }
    defaultShader_ = materials_[0].shader;
    damageSystem_.addDeathListener([this](Damageable& e) { onPieceDeath(e); });
    damageSystem_.addDeathListener([this](Damageable& e) { onChunkDeath(e); });
}

DebrisSystem::~DebrisSystem() {
    clear();
    UnloadMesh(cubeMesh_);
    for (auto& material : materials_) {
        // Shared lighting shader is owned by LightingSystem.
        material.shader = defaultShader_;
        UnloadMaterial(material);
    }
}

void DebrisSystem::setShader(const Shader& shader) {
    for (auto& material : materials_) material.shader = shader;
}

void DebrisSystem::onPieceDeath(Damageable& entity) {
    auto* piece = dynamic_cast<BuildingPiece*>(&entity);
    if (piece) spawnFromPiece(*piece);
}

void DebrisSystem::onChunkDeath(Damageable& entity) {
    for (size_t i = 0; i < chunks_.size(); i++) {
        if (chunks_[i].get() == &entity) {
            removeChunkAt(i);
            return;
        }
    }
}

// --- Spawning ----------------------------------------------------------------------

int DebrisSystem::randomChunkCount() const {
    return chunksPerPieceMin_ +
           GetRandomValue(0, chunksPerPieceMax_ - chunksPerPieceMin_);
}

int DebrisSystem::spawnFromPiece(const BuildingPiece& piece) {
    // Chunks fill the piece's world-space box.
    const Vector3 size = Vector3Scale(piece.half, 2.0f);
    const float baseSize = std::min(std::min(size.x, size.y), size.z);
    int count = randomChunkCount();
    int spawned = 0;
    for (int i = 0; i < count; i++) {
        const Vector3 position{piece.center.x + randRange(size.x * 0.5f),
                               piece.center.y + randRange(size.y * 0.5f),
                               piece.center.z + randRange(size.z * 0.5f)};
        if (spawnChunk(position, baseSize, piece.type)) spawned++;
    }
    return spawned;
}

int DebrisSystem::spawnBurst(const Vector3& center, float size, int count, PieceType type) {
    if (count <= 0) count = randomChunkCount();
    int spawned = 0;
    for (int i = 0; i < count; i++) {
        const Vector3 position{center.x + randRange(size * 0.5f),
                               center.y + randRange(size * 0.5f),
                               center.z + randRange(size * 0.5f)};
        if (spawnChunk(position, size, type)) spawned++;
    }
    return spawned;
}

bool DebrisSystem::spawnChunk(const Vector3& position, float baseSize, PieceType type) {
    if (static_cast<int>(chunks_.size()) >= kMaxChunks) removeChunkAt(0);  // evict oldest

    auto chunk = std::make_unique<Chunk>();
    const float size = std::clamp(baseSize * (0.28f + rand01() * 0.3f), kMinChunkSize, kMaxChunkSize);
    chunk->scale = Vector3{size * (0.7f + rand01() * 0.6f), size * (0.7f + rand01() * 0.6f), size};
    chunk->baseScale = chunk->scale.x;
    chunk->half = size * 0.5f;
    chunk->position = Vector3{position.x, std::max(chunk->half, position.y), position.z};
    chunk->rotation = Vector3{rand01() * 2.0f * PI, rand01() * 2.0f * PI, rand01() * 2.0f * PI};
    chunk->velocity = Vector3{randRange(3.5f), 2.0f + rand01() * 3.5f, randRange(3.5f)};
    chunk->spin = Vector3{randRange(8.0f), randRange(8.0f), randRange(8.0f)};
    chunk->type = type;
    chunk->health = 10.0f;  // two 5-damage laser beams destroy a chunk
    chunk->maxHealth = 10.0f;
    damageSystem_.registerEntity(*chunk);
    chunks_.push_back(std::move(chunk));
    return true;
}

void DebrisSystem::removeChunkAt(size_t index) {
    if (index >= chunks_.size()) return;
    // Chunks can despawn without dying (robot contact, lifetime); drop them
    // from the DamageSystem registry so lasers stop hitting them.
    damageSystem_.unregister(*chunks_[index]);
    chunks_.erase(chunks_.begin() + static_cast<long>(index));
}

// --- Simulation ----------------------------------------------------------------------

void DebrisSystem::update(float dt, const std::vector<Vector3>& robotPositions) {
    for (size_t i = chunks_.size(); i-- > 0;) {
        Chunk& chunk = *chunks_[i];

        // --- Robot contact: despawn instantly --------------------------------
        bool touched = false;
        for (const Vector3& robot : robotPositions) {
            Vector3 toChunk = Vector3Subtract(chunk.position, robot);
            // Feet-relative: full radius horizontally, relaxed vertically so a
            // chunk at knee height still counts.
            toChunk.y *= 0.5f;
            if (Vector3LengthSqr(toChunk) <= despawnRadius_ * despawnRadius_) {
                touched = true;
                break;
            }
        }
        if (touched) {
            removeChunkAt(i);
            continue;
        }

        // --- Tumble + gravity ------------------------------------------------
        chunk.age += dt;
        if (!chunk.settled) {
            chunk.velocity.y -= kGravity * dt;
            chunk.position = Vector3Add(chunk.position, Vector3Scale(chunk.velocity, dt));
            chunk.rotation = Vector3Add(chunk.rotation, Vector3Scale(chunk.spin, dt));

            // Ground bounce/settle (surface at y = 0, underground basement at y = -14.4).
            const float floorY = (chunk.position.y < -0.5f) ? -14.4f : 0.0f;
            if (chunk.position.y < floorY + chunk.half) {
                chunk.position.y = floorY + chunk.half;
                if (chunk.velocity.y < -1.5f) {
                    chunk.velocity.y *= -0.35f;  // small bounce
                    chunk.velocity.x *= 0.55f;
                    chunk.velocity.z *= 0.55f;
                    chunk.spin = Vector3Scale(chunk.spin, 0.5f);
                } else {
                    chunk.velocity = Vector3{};
                    chunk.spin = Vector3{};
                    chunk.settled = true;
                }
            }
        }

        // --- Lifetime: shrink out at the end, then despawn --------------------
        const float remaining = kChunkLifetime - chunk.age;
        if (remaining <= 0.0f || chunk.position.y < -25.0f) {
            removeChunkAt(i);
            continue;
        }
        if (remaining < kShrinkTime) {
            const float shrink = remaining / kShrinkTime;
            const float s = std::max(0.001f, chunk.baseScale * shrink);
            chunk.scale = Vector3{s, s, s};
        }
    }
}

// --- Rendering ---------------------------------------------------------------------------

void DebrisSystem::draw(const geom::Frustum* frustum) const {
    for (const auto& chunk : chunks_) {
        if (frustum != nullptr &&
            !frustum->intersectsSphere(chunk->position, chunk->half * 1.8f)) {
            continue;
        }
        const Quaternion q = QuaternionFromEuler(chunk->rotation.x, chunk->rotation.y,
                                                 chunk->rotation.z);
        // World transform: v' = T * R * S * v (scale first, translation last).
        // raymath composes left-to-right as b*a, so T*R*S is built as
        // MatrixMultiply(MatrixMultiply(S, R), T).
        const Matrix transform = MatrixMultiply(
            MatrixMultiply(MatrixScale(chunk->scale.x, chunk->scale.y, chunk->scale.z),
                           QuaternionToMatrix(q)),
            MatrixTranslate(chunk->position.x, chunk->position.y, chunk->position.z));
        const int materialIndex =
            std::clamp(static_cast<int>(chunk->type), 0,
                       static_cast<int>(PieceType::Count) - 1);
        DrawMesh(cubeMesh_, materials_[materialIndex], transform);
    }
}

void DebrisSystem::clear() {
    while (!chunks_.empty()) removeChunkAt(chunks_.size() - 1);
}
