#include "weapons/LaserSystem.hpp"

#include "core/MatchConfig.hpp"
#include "math/Geom.hpp"

namespace {
constexpr Color kPlayerBeamColor = ColorHex(0x4da3ff);
constexpr Color kAiBeamColor = ColorHex(0xff4d4d);
constexpr Color kPlayerCoreColor = ColorHex(0xd8ecff);
constexpr Color kAiCoreColor = ColorHex(0xffd9d9);
/** Glow/core material alphas (JS beam opacity was 0.9). */
constexpr unsigned char kGlowAlpha = static_cast<unsigned char>(0.55f * 255.0f);
constexpr unsigned char kCoreAlpha = static_cast<unsigned char>(0.90f * 255.0f);

Material makeBeamMaterial(Color color, unsigned char alpha) {
    Material material = LoadMaterialDefault();
    color.a = alpha;
    material.maps[MATERIAL_MAP_DIFFUSE].color = color;
    return material;
}
}  // namespace

LaserSystem::LaserSystem(DamageSystem& damageSystem, const Arena* arena)
    : damageSystem_(damageSystem), arena_(arena) {
    cylinder_ = GenMeshCylinder(1.0f, 1.0f, 6);
    // raylib's GenMeshCylinder pivots at its base (y in [0,1]) and uploads the
    // mesh immediately, so shift the vertices down by half a unit and refresh
    // the GPU buffer; the draw transform scales/translates around the midpoint.
    for (int i = 0; i < cylinder_.vertexCount; i++) {
        cylinder_.vertices[i * 3 + 1] -= 0.5f;
    }
    if (cylinder_.vboId != nullptr) {
        UpdateMeshBuffer(cylinder_, 0, cylinder_.vertices,
                         cylinder_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }
    playerGlowMaterial_ = makeBeamMaterial(kPlayerBeamColor, kGlowAlpha);
    aiGlowMaterial_ = makeBeamMaterial(kAiBeamColor, kGlowAlpha);
    playerCoreMaterial_ = makeBeamMaterial(kPlayerCoreColor, kCoreAlpha);
    aiCoreMaterial_ = makeBeamMaterial(kAiCoreColor, kCoreAlpha);
}

LaserSystem::~LaserSystem() {
    UnloadMesh(cylinder_);
    UnloadMaterial(playerGlowMaterial_);
    UnloadMaterial(aiGlowMaterial_);
    UnloadMaterial(playerCoreMaterial_);
    UnloadMaterial(aiCoreMaterial_);
}

float LaserSystem::fire(const LaserShot& shot) {
    float totalDamage = 0.0f;
    // One beam per surviving arm; each runs muzzle -> aimPoint.
    if (shot.fireLeft) {
        totalDamage += fireBeam(shot.muzzleLeft, shot.aimPoint, shot.source);
    }
    if (shot.fireRight) {
        totalDamage += fireBeam(shot.muzzleRight, shot.aimPoint, shot.source);
    }
    return totalDamage;
}

LaserSystem::BeamTrace LaserSystem::traceBeam(const Vector3& muzzle,
                                              const Vector3& aimPoint,
                                              const Damageable* source) const {
    BeamTrace trace{};
    trace.end = muzzle;

    // Direction: from the muzzle toward the aim point (a full 3D aim, so
    // raised/lowered arms and camera pitch are respected).
    Vector3 direction = Vector3Subtract(aimPoint, muzzle);
    if (Vector3LengthSqr(direction) < 1e-8f) return trace;
    direction = Vector3Normalize(direction);

    // --- Raycast: first obstacle or opposing entity along the ray -----------
    // Target list: every live registered entity except the source (so a beam
    // can never clip its own arm and self-damage), plus the arena's boundary
    // walls. Dead entities are skipped — a destroyed piece stops blocking
    // beams the moment it dies. The ray also reports which robot body section
    // (torso/head/arm/leg) it struck so damage can be routed there.
    const Ray ray{muzzle, direction};
    float bestT = kBeamRange;
    for (Damageable* entity : damageSystem_.entities()) {
        if (entity == source || !damageSystem_.isAlive(*entity)) continue;
        RobotPart part = RobotPart::None;
        const float t = entity->rayHit(ray, bestT, &part);
        if (t >= 0.0f && t < bestT) {
            bestT = t;
            trace.entity = entity;
            trace.part = part;
        }
    }
    if (arena_) {
        for (const BoundingBox& box : arena_->obstacles()) {
            const float t = geom::rayAabb(muzzle, direction, box, bestT);
            if (t >= 0.0f && t < bestT) {
                bestT = t;
                trace.entity = nullptr;  // level geometry blocks the beam
                trace.part = RobotPart::None;
            }
        }
    }

    trace.end = Vector3Add(muzzle, Vector3Scale(direction, bestT));
    trace.distance = bestT;
    return trace;
}

bool LaserSystem::wouldHitFriendly(const LaserShot& shot) const {
    if (shot.source == nullptr) return false;

    const auto hitsAlly = [&](const Vector3& muzzle) {
        const BeamTrace trace = traceBeam(muzzle, shot.aimPoint, shot.source);
        return trace.entity != nullptr && trace.entity != shot.source &&
               trace.entity->teamId == shot.source->teamId &&
               damageSystem_.isAlive(*trace.entity);
    };
    return (shot.fireLeft && hitsAlly(shot.muzzleLeft)) ||
           (shot.fireRight && hitsAlly(shot.muzzleRight));
}

float LaserSystem::fireBeam(const Vector3& muzzle, const Vector3& aimPoint,
                            const Damageable* source) {
    const BeamTrace trace = traceBeam(muzzle, aimPoint, source);
    const Vector3& end = trace.end;

    // --- Damage --------------------------------------------------------------
    // Any entity hit here is by construction the opposing robot or a
    // damageable world object (piece, debris chunk). Robot hits carry the
    // struck body section so the damage lands in that section's health pool.
    float damageDealt = 0.0f;
    if (trace.entity != nullptr && damageSystem_.isAlive(*trace.entity)) {
        damageSystem_.applyDamage(*trace.entity, kBeamDamage, end, trace.part);
        damageDealt = kBeamDamage;
    }

    // --- Beam -----------------------------------------------------------------
    if (Vector3Distance(muzzle, end) >= 0.01f) {
        // Friendly beams (player's team) are blue; hostile beams are red.
        const bool friendly = source != nullptr && source->teamId == kPlayerTeam;
        beams_.push_back(Beam{muzzle, end, friendly, 0.0f});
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

    // Additive blending keeps beams a bright overlay that never dims the
    // scene (the JS used AdditiveBlending + depthWrite:false). Each beam is a
    // wide coloured glow with a brighter near-white core drawn first.
    BeginBlendMode(BLEND_ADDITIVE);
    for (const Beam& beam : beams_) {
        const float length = Vector3Distance(beam.origin, beam.end);
        if (length < 0.01f) continue;

        // Fade by shrinking toward 60% radius; keep the beam chunky until it
        // is removed at the end of its lifetime.
        const float t = std::min(beam.age / kBeamLifetime, 1.0f);
        const float fade = 1.0f - 0.4f * t;
        const float glowRadius = kBeamGlowRadius * fade;
        const float coreRadius = kBeamCoreRadius * fade;

        // Orient the +Y cylinder along (end - origin), centered midway.
        // raymath composes left-to-right as b*a, so T*R*S is built as
        // MatrixMultiply(MatrixMultiply(S, R), T).
        const Vector3 axis = Vector3Normalize(Vector3Subtract(beam.end, beam.origin));
        const Quaternion q = QuaternionFromVector3ToVector3(Vector3{0.0f, 1.0f, 0.0f}, axis);
        const Matrix rotation = QuaternionToMatrix(q);
        const Vector3 mid{
            (beam.origin.x + beam.end.x) * 0.5f,
            (beam.origin.y + beam.end.y) * 0.5f,
            (beam.origin.z + beam.end.z) * 0.5f,
        };

        auto drawLayer = [&](float radius, const Material& material) {
            const Matrix transform = MatrixMultiply(
                MatrixMultiply(MatrixScale(radius, length, radius), rotation),
                MatrixTranslate(mid.x, mid.y, mid.z));
            DrawMesh(cylinder_, material, transform);
        };

        drawLayer(coreRadius, beam.friendly ? playerCoreMaterial_ : aiCoreMaterial_);
        drawLayer(glowRadius, beam.friendly ? playerGlowMaterial_ : aiGlowMaterial_);
    }
    EndBlendMode();
}
