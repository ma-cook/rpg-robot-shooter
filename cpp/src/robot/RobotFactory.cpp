#include "robot/RobotFactory.hpp"

#include "math/Geom.hpp"

RobotRig::RobotRig(const RobotColors& colors) {
    baseBody_ = ColorHex(colors.body);
    baseAccent_ = ColorHex(colors.accent);
    bodyMaterial_ = LoadMaterialDefault();
    accentMaterial_ = LoadMaterialDefault();

    leg_ = GenMeshCube(0.45f, kLegHeight, 0.45f);
    foot_ = GenMeshCube(0.5f, 0.2f, 0.75f);
    torso_ = GenMeshCube(1.4f, 1.2f, 0.8f);
    head_ = GenMeshCube(0.6f, 0.6f, 0.6f);
    visor_ = GenMeshCube(0.44f, 0.16f, 0.06f);
    chest_ = GenMeshCube(0.9f, 0.6f, 0.06f);
    pad_ = GenMeshCube(0.55f, 0.18f, 0.55f);
    arm_ = GenMeshCube(0.28f, 0.28f, kArmLen);
    barrel_ = GenMeshCylinder(0.075f, kBarrelLength, 10);
}

RobotRig::~RobotRig() { unload(); }

void RobotRig::unload() {
    UnloadMesh(leg_);
    UnloadMesh(foot_);
    UnloadMesh(torso_);
    UnloadMesh(head_);
    UnloadMesh(visor_);
    UnloadMesh(chest_);
    UnloadMesh(pad_);
    UnloadMesh(arm_);
    UnloadMesh(barrel_);
    UnloadMaterial(bodyMaterial_);
    UnloadMaterial(accentMaterial_);
}

namespace {
/** Group transform: translate to the feet, rotate yaw around Y. */
Matrix groupMatrix(const RobotRig& rig) {
    return MatrixMultiply(
        MatrixRotateY(rig.yaw),
        MatrixTranslate(rig.position.x, rig.position.y, rig.position.z));
}

/** part: local matrix relative to the group origin, drawn with a material. */
void drawPart(const RobotRig& rig, const Mesh& mesh, const Material& material,
              const Matrix& local) {
    DrawMesh(mesh, material, MatrixMultiply(local, groupMatrix(rig)));
}
}  // namespace

void RobotRig::draw() const {
    // Damage flash overrides the base colors (the JS rig swaps its materials'
    // emissive; the port swaps the diffuse colors directly).
    const Color body = flashTimer > 0.0f ? ColorHex(0xff4d4d) : baseBody_;
    const Color accent =
        flashTimer > 0.0f ? ColorLerp(baseAccent_, WHITE, 0.5f) : baseAccent_;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = body;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = accent;

    if (!visible) return;

    // --- Legs (swing on X around the hip) ------------------------------------
    for (const int side : {-1, 1}) {
        const float legX = side < 0 ? legLeftX : legRightX;
        const Vector3 hip{static_cast<float>(side) * kLegOffsetX, kLegHeight, 0.0f};
        // Leg geometry hangs from the hip: center at hip + Rx(legX) * (0, -h/2, 0).
        const Vector3 center = Vector3Add(
            hip, Vector3RotateByAxisAngle(Vector3{0.0f, -kLegHeight * 0.5f, 0.0f},
                                          Vector3{1.0f, 0.0f, 0.0f}, legX));
        const Matrix swing = MatrixMultiply(
            MatrixTranslate(center.x, center.y, center.z), MatrixRotateX(legX));
        drawPart(*this, leg_, bodyMaterial_, swing);

        // Foot rides on the leg: hip + Rx(legX) * (0, -legH + 0.1, 0.1).
        const Vector3 footCenter = Vector3Add(
            hip, Vector3RotateByAxisAngle(Vector3{0.0f, -kLegHeight + 0.1f, 0.1f},
                                          Vector3{1.0f, 0.0f, 0.0f}, legX));
        drawPart(*this, foot_, accentMaterial_,
                 MatrixMultiply(MatrixTranslate(footCenter.x, footCenter.y, footCenter.z),
                                MatrixRotateX(legX)));
    }

    // --- Torso / chest / head / visor ----------------------------------------
    drawPart(*this, torso_, bodyMaterial_, MatrixTranslate(0.0f, kLegHeight + 0.6f, 0.0f));
    drawPart(*this, chest_, accentMaterial_,
             MatrixTranslate(0.0f, kLegHeight + 0.6f, 0.4f + 0.03f));
    const float headY = kLegHeight + 1.2f + 0.3f;  // == kRobotEyeHeight
    drawPart(*this, head_, bodyMaterial_, MatrixTranslate(0.0f, headY, 0.0f));
    drawPart(*this, visor_, accentMaterial_, MatrixTranslate(0.0f, headY + 0.02f, 0.33f));

    // --- Shoulder pads (above the pivots; they do not rotate with the arms) --
    for (const int side : {-1, 1}) {
        drawPart(*this, pad_, bodyMaterial_,
                 MatrixTranslate(static_cast<float>(side) * kShoulderX, kShoulderY + 0.18f,
                                 kShoulderZ));
    }

    // --- Arms (pivot at the shoulders; aim by rotating on X) ------------------
    for (const int side : {-1, 1}) {
        const Vector3 pivot{static_cast<float>(side) * kShoulderX, kShoulderY, kShoulderZ};
        const Matrix pivotRot = MatrixMultiply(
            MatrixTranslate(pivot.x, pivot.y, pivot.z), MatrixRotateX(armPivotX));
        // Arm extends forward (+Z) from the pivot.
        drawPart(*this, arm_, bodyMaterial_,
                 MatrixMultiply(MatrixTranslate(0.0f, 0.0f, kArmLen * 0.5f), pivotRot));
        // Barrel: a +Y cylinder laid along +Z with an extra X rotation.
        const Matrix barrelLocal = MatrixMultiply(
            MatrixTranslate(0.0f, 0.0f, kArmLen + kBarrelLength * 0.5f), pivotRot);
        drawPart(*this, barrel_, accentMaterial_,
                 MatrixMultiply(MatrixRotateX(PI * 0.5f), barrelLocal));
    }
}

Vector3 RobotRig::muzzleWorld(bool left) const {
    const float side = left ? -1.0f : 1.0f;
    const Vector3 pivot{side * kShoulderX, kShoulderY, kShoulderZ};
    // Muzzle tip: pivot + Rx(armPivotX) * (0, 0, reach), in group space.
    const Vector3 local = Vector3Add(
        pivot, Vector3RotateByAxisAngle(Vector3{0.0f, 0.0f, kRobotMuzzleReach},
                                        Vector3{1.0f, 0.0f, 0.0f}, armPivotX));
    const Vector3 rotated = Vector3RotateByAxisAngle(local, Vector3{0.0f, 1.0f, 0.0f}, yaw);
    return Vector3Add(position, rotated);
}

float RobotRig::rayHit(const Ray& ray, float maxDist) const {
    // Torso and head boxes, oriented by yaw around the rig origin.
    const float torsoT = geom::rayObb(ray.position, ray.direction,
                                      Vector3Add(position, Vector3{0.0f, 2.0f, 0.0f}),
                                      Vector3{0.7f, 0.6f, 0.4f}, yaw, 0.0f, maxDist);
    const float headT = geom::rayObb(ray.position, ray.direction,
                                     Vector3Add(position, Vector3{0.0f, 2.9f, 0.0f}),
                                     Vector3{0.3f, 0.3f, 0.3f}, yaw, 0.0f, maxDist);
    if (torsoT < 0.0f) return headT;
    if (headT < 0.0f) return torsoT;
    return std::min(torsoT, headT);
}
