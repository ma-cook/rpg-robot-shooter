#include "weapons/LaserSystem.hpp"

#include "math/Geom.hpp"
#include "player/PlayerRobot.hpp"

namespace {
constexpr Color kPlayerBeamColor = ColorHex(0x4da3ff);
constexpr Color kAiBeamColor = ColorHex(0xff4d4d);
/** Beam material alpha (JS opacity 0.9). */
constexpr unsigned char kBeamAlpha = static_cast<unsigned char>(0.9f * 255.0f);
}  // namespace

LaserSystem::LaserSystem(DamageSystem& damageSystem, const Arena* arena)
    : damageSystem_(damageSystem), arena_(arena) {
    cylinder_ = GenMeshCylinder(1.0f, 1.0f, 6);
    playerBeamMaterial_ = LoadMaterialDefault();
    playerBeamMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        Color{kPlayerBeamColor.r, kPlayerBeamColor.g, kPlayerBeamColor.b, kBeamAlpha};
    aiBeamMaterial_ = LoadMaterialDefault();
    aiBeamMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        Color{kAiBeamColor.r, kAiBeamColor.g, kAiBeamColor.b, kBeamAlpha};
}

LaserSystem::~LaserSystem() {
    UnloadMesh(cylinder_);
    UnloadMaterial(playerBeamMaterial_);
    UnloadMaterial(aiBeamMaterial_);
}

float LaserSystem::fire(const LaserShot& shot) {
    float totalDamage = 0.0f;
    // One beam per arm; both run muzzle -> aimPoint.
    totalDamage += fireBeam(shot.muzzleLeft, shot.aimPoint, shot.source);
    totalDamage += fireBeam(shot.muzzleRight, shot.aimPoint, shot.source);
    return totalDamage;
}

float LaserSystem::fireBeam(const Vector3& muzzle, const Vector3& aimPoint,
                            const Damageable* source) {
    // Direction: from the muzzle toward the aim point (a full 3D aim, so
    // raised/lowered arms and camera pitch are respected).
    Vector3 direction = Vector3Subtract(aimPoint, muzzle);
    if (Vector3LengthSqr(direction) < 1e-8f) return 0.0f;
    direction = Vector3Normalize(direction);

    // --- Raycast: first obstacle or opposing entity along the ray -----------
    // Target list: every live registered entity except the source (so a beam
    // can never clip its own arm and self-damage), plus the arena's walls and
    // obstacle boxes. Dead entities are skipped — a destroyed piece stops
    // blocking beams the moment it dies.
    const Ray ray{muzzle, direction};
    float bestT = kBeamRange;
    Damageable* hitEntity = nullptr;

    for (Damageable* entity : damageSystem_.entities()) {
        if (entity == source || !damageSystem_.isAlive(*entity)) continue;
        const float t = entity->rayHit(ray, bestT);
        if (t >= 0.0f && t < bestT) {
            bestT = t;
            hitEntity = entity;
        }
    }
    if (arena_) {
        for (const BoundingBox& box : arena_->obstacles()) {
            const float t = geom::rayAabb(muzzle, direction, box, bestT);
            if (t >= 0.0f && t < bestT) {
                bestT = t;
                hitEntity = nullptr;  // level geometry blocks the beam
            }
        }
    }

    // Beam endpoint: the hit point, or full range into the void.
    const Vector3 end = Vector3Add(muzzle, Vector3Scale(direction, bestT));

    // --- Damage --------------------------------------------------------------
    // Any entity hit here is by construction the opposing robot or a
    // damageable world object (piece, debris chunk).
    float damageDealt = 0.0f;
    if (hitEntity && damageSystem_.isAlive(*hitEntity)) {
        damageSystem_.applyDamage(*hitEntity, kBeamDamage, end);
        damageDealt = kBeamDamage;
    }

    // --- Beam -----------------------------------------------------------------
    if (Vector3Distance(muzzle, end) >= 0.01f) {
        // Beam color is keyed off the source: the player robot shoots blue
        // beams, anything else (the AI robot) red.
        const bool fromPlayer = dynamic_cast<const PlayerRobot*>(source) != nullptr;
        beams_.push_back(Beam{muzzle, end, fromPlayer, 0.0f});
    }

    return damageDealt;
}

void LaserSystem::update(float dt) {
    for (size_t i = beams_.size(); i-- > 0;) {
        Beam& beam = beams_[i];
        beam.age += dt;
        if (beam.age / kBeamLifetime >= 1.0f) {
            beams_.erase(beams_.begin() + static_cast<long>(i));
        }
    }
}

void LaserSystem::draw() const {
    if (beams_.empty()) return;

    // Additive blending + no depth write keeps beams a bright overlay that
    // never occludes the scene (the JS used AdditiveBlending + depthWrite:false).
    BeginBlendMode(BLEND_ADDITIVE);
    for (const Beam& beam : beams_) {
        const float length = Vector3Distance(beam.origin, beam.end);
        if (length < 0.01f) continue;

        // Fade by shrinking the beam's radius over its lifetime.
        const float t = std::min(beam.age / kBeamLifetime, 1.0f);
        const float radius = kBeamRadius * (1.0f - t) + 0.004f;

        // Orient the +Y cylinder along (end - origin), centered midway.
        const Vector3 axis = Vector3Normalize(Vector3Subtract(beam.end, beam.origin));
        const Quaternion q = QuaternionFromVector3ToVector3(Vector3{0.0f, 1.0f, 0.0f}, axis);
        const Matrix transform = MatrixMultiply(
            MatrixTranslate((beam.origin.x + beam.end.x) * 0.5f,
                            (beam.origin.y + beam.end.y) * 0.5f,
                            (beam.origin.z + beam.end.z) * 0.5f),
            MatrixMultiply(QuaternionToMatrix(q), MatrixScale(radius, length, radius)));
        DrawMesh(cylinder_, beam.fromPlayer ? playerBeamMaterial_ : aiBeamMaterial_, transform);
    }
    EndBlendMode();
}
