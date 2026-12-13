#include "robot/RobotFactory.hpp"

#include "math/Geom.hpp"

RobotRig::RobotRig(const RobotColors& colors) {
    baseBody_ = ColorHex(colors.body);
    baseAccent_ = ColorHex(colors.accent);
    bodyMaterial_ = LoadMaterialDefault();
    accentMaterial_ = LoadMaterialDefault();

    thigh_ = GenMeshCube(kThighWidth, kThighLen, kThighWidth);
    shin_ = GenMeshCube(kShinWidth, kShinLen, kShinWidth);
    foot_ = GenMeshCube(kFootWidth, kFootHeight, kFootLength);
    joint_ = GenMeshCube(0.34f, 0.28f, 0.34f);
    torso_ = GenMeshCube(1.4f, 1.2f, 0.8f);
    head_ = GenMeshCube(0.6f, 0.6f, 0.6f);
    visor_ = GenMeshCube(0.44f, 0.16f, 0.06f);
    chest_ = GenMeshCube(0.9f, 0.6f, 0.06f);
    pad_ = GenMeshCube(0.55f, 0.18f, 0.55f);
    upperArm_ = GenMeshCube(kUpperArmWidth, kUpperArmWidth, kUpperArmLen);
    lowerArm_ = GenMeshCube(kLowerArmWidth, kLowerArmWidth, kLowerArmLen);
    gunMount_ = GenMeshCube(0.30f, 0.24f, 0.24f);
    barrel_ = GenMeshCylinder(0.075f, kBarrelLength, 10);
    // raylib's cylinder pivot is at its base and the mesh is uploaded during
    // generation; center it on the wrist..muzzle span and refresh the GPU copy.
    for (int i = 0; i < barrel_.vertexCount; i++) {
        barrel_.vertices[i * 3 + 1] -= kBarrelLength * 0.5f;
    }
    if (barrel_.vboId != nullptr) {
        UpdateMeshBuffer(barrel_, 0, barrel_.vertices,
                         barrel_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }
}

RobotRig::~RobotRig() { unload(); }

void RobotRig::unload() {
    UnloadMesh(thigh_);
    UnloadMesh(shin_);
    UnloadMesh(foot_);
    UnloadMesh(joint_);
    UnloadMesh(torso_);
    UnloadMesh(head_);
    UnloadMesh(visor_);
    UnloadMesh(chest_);
    UnloadMesh(pad_);
    UnloadMesh(upperArm_);
    UnloadMesh(lowerArm_);
    UnloadMesh(gunMount_);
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

/**
 * Part transform: rotate the part about its own origin, then place its center
 * at `center` in group space (raymath's multiply is reversed: T * R).
 */
Matrix partTransform(const Vector3& center, float rotationX) {
    return MatrixMultiply(MatrixRotateX(rotationX),
                          MatrixTranslate(center.x, center.y, center.z));
}

/** part: local matrix relative to the group origin, drawn with a material. */
void drawPart(const RobotRig& rig, const Mesh& mesh, const Material& material,
              const Matrix& local) {
    DrawMesh(mesh, material, MatrixMultiply(local, groupMatrix(rig)));
}

/** Orthonormal camera basis used by the first-person viewmodel. */
struct CameraBasis {
    Vector3 right;
    Vector3 up;
    Vector3 forward;
};

CameraBasis cameraBasis(const Camera3D& camera) {
    CameraBasis basis;
    basis.forward = Vector3Normalize(Vector3Subtract(camera.target, camera.position));

    // Screen-right is forward x up for a right-handed camera looking along
    // +Z (raylib convention). Using up x forward yields a reflection, which
    // flips triangle winding and gets the viewmodel backface-culled.
    Vector3 right = Vector3CrossProduct(basis.forward, camera.up);
    if (Vector3Length(right) < 1e-6f) {
        // Degenerate look direction (straight up/down): fall back to world X.
        right = Vector3{1.0f, 0.0f, 0.0f};
    }
    basis.right = Vector3Normalize(right);
    basis.up = Vector3Normalize(Vector3CrossProduct(basis.right, basis.forward));
    return basis;
}

Vector3 basisPoint(const CameraBasis& basis, const Vector3& local) {
    return Vector3Add(
        Vector3Add(Vector3Scale(basis.right, local.x), Vector3Scale(basis.up, local.y)),
        Vector3Scale(basis.forward, local.z));
}

/** Rotation matrix taking first-person local axes into world space. */
Matrix basisRotation(const CameraBasis& basis) {
    return Matrix{
        basis.right.x, basis.up.x, basis.forward.x, 0.0f,
        basis.right.y, basis.up.y, basis.forward.y, 0.0f,
        basis.right.z, basis.up.z, basis.forward.z, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
}
}  // namespace

void RobotRig::applyMaterialColors() const {
    // Damage flash overrides the base colors.
    const Color body = flashTimer > 0.0f ? ColorHex(0xff4d4d) : baseBody_;
    const Color accent =
        flashTimer > 0.0f ? ColorLerp(baseAccent_, WHITE, 0.5f) : baseAccent_;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = body;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = accent;
}

Vector3 RobotRig::localToWorld(const Vector3& local) const {
    return Vector3Add(position, Vector3RotateByAxisAngle(local, Vector3{0.0f, 1.0f, 0.0f}, yaw));
}

float RobotRig::shoulderElevation() const {
    const float elevation = armAimPitch - kHipDroop * (1.0f - armRaise);
    return std::max(-kMaxShoulderElev, std::min(kMaxShoulderElev, elevation));
}

RobotRig::LegPose RobotRig::legPose(bool left) const {
    LegPose pose;
    const float side = left ? -1.0f : 1.0f;
    const Vector3 xAxis{1.0f, 0.0f, 0.0f};
    const Vector3 down{0.0f, -1.0f, 0.0f};

    pose.thighPitch = left ? legLeftX : legRightX;
    pose.shinPitch = pose.thighPitch + (left ? kneeLeftX : kneeRightX);

    pose.hip = Vector3{side * kLegOffsetX, kLegHeight, 0.0f};
    const Vector3 thighDir = Vector3RotateByAxisAngle(down, xAxis, pose.thighPitch);
    const Vector3 shinDir = Vector3RotateByAxisAngle(down, xAxis, pose.shinPitch);
    pose.knee = Vector3Add(pose.hip, Vector3Scale(thighDir, kThighLen));
    pose.ankle = Vector3Add(pose.knee, Vector3Scale(shinDir, kShinLen));

    // The foot stays level (parallel to the ground) regardless of leg bend.
    pose.footPitch = 0.0f;
    pose.footCenter = Vector3Add(pose.ankle,
                                 Vector3{0.0f, -kFootHeight * 0.5f, kFootForward});
    return pose;
}

RobotRig::ArmPose RobotRig::armPose(bool left) const {
    ArmPose pose;
    const float side = left ? -1.0f : 1.0f;
    const float shoulderElev = shoulderElevation();

    pose.shoulder = Vector3{side * kShoulderX, kShoulderY, kShoulderZ};
    const Vector3 upperDir{
        0.0f, std::sin(shoulderElev), std::cos(shoulderElev)};
    const Vector3 lowerDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};

    pose.elbow = Vector3Add(pose.shoulder, Vector3Scale(upperDir, kUpperArmLen));
    pose.wrist = Vector3Add(pose.elbow, Vector3Scale(lowerDir, kLowerArmLen));
    pose.muzzle = Vector3Add(pose.wrist, Vector3Scale(lowerDir, kBarrelLength));
    pose.upperPitch = -shoulderElev;
    pose.lowerPitch = -armAimPitch;
    return pose;
}

RobotRig::ArmPose RobotRig::fpArmPose(bool left) const {
    ArmPose pose;
    const float side = left ? -1.0f : 1.0f;

    // The viewmodel is fixed to the camera: forearms aim slightly inward
    // (converging toward the crosshair) and tilt up a little so the barrels
    // are not seen exactly end-on. Only the shoulders drop in hip-fire.
    const float yaw = -side * kFpConverge;
    const float yawCos = std::cos(yaw);
    const float yawSin = std::sin(yaw);
    const float shoulderElev = -kFpHipDroop * (1.0f - armRaise);
    const float upperCos = std::cos(shoulderElev);
    const float forearmPitch = kFpForearmPitch;
    const float lowerCos = std::cos(forearmPitch);

    pose.shoulder = Vector3{side * kFpShoulderX, 0.0f, 0.0f};
    const Vector3 upperDir{yawSin * upperCos, std::sin(shoulderElev), yawCos * upperCos};
    const Vector3 lowerDir{yawSin * lowerCos, std::sin(forearmPitch), yawCos * lowerCos};

    pose.elbow = Vector3Add(pose.shoulder, Vector3Scale(upperDir, kUpperArmLen));
    pose.wrist = Vector3Add(pose.elbow, Vector3Scale(lowerDir, kLowerArmLen));
    pose.muzzle = Vector3Add(pose.wrist, Vector3Scale(lowerDir, kBarrelLength));
    pose.upperPitch = -shoulderElev;
    pose.lowerPitch = -forearmPitch;
    pose.upperYaw = yaw;
    pose.lowerYaw = yaw;
    return pose;
}

void RobotRig::poseWalk(float phase) {
    const float swing = std::sin(phase) * kWalkHipAmplitude;
    legLeftX = swing;
    legRightX = -swing;

    // Knees bend during the forward swing (opposite legs, half a cycle apart).
    kneeLeftX = std::max(0.0f, -std::cos(phase)) * kWalkKneeAmplitude;
    kneeRightX = std::max(0.0f, std::cos(phase)) * kWalkKneeAmplitude;
}

void RobotRig::settleWalk(float dt) {
    const float settle = 1.0f - std::exp(-kWalkSettleRate * dt);
    legLeftX += -legLeftX * settle;
    legRightX += -legRightX * settle;
    kneeLeftX += -kneeLeftX * settle;
    kneeRightX += -kneeRightX * settle;
}

void RobotRig::aimArms(float aimPitch, float raiseBlend) {
    armAimPitch = std::max(-kMaxArmPitch, std::min(kMaxArmPitch, aimPitch));
    armRaise = std::max(0.0f, std::min(1.0f, raiseBlend));
}

void RobotRig::draw() const {
    applyMaterialColors();
    if (!visible) return;

    // --- Legs: hip -> thigh -> knee -> shin -> level foot ---------------------
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const LegPose leg = legPose(left);

        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        drawPart(*this, thigh_, bodyMaterial_, partTransform(thighCenter, leg.thighPitch));

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        drawPart(*this, shin_, bodyMaterial_, partTransform(shinCenter, leg.shinPitch));

        drawPart(*this, joint_, accentMaterial_, partTransform(leg.knee, leg.shinPitch));
        drawPart(*this, foot_, accentMaterial_,
                 partTransform(leg.footCenter, leg.footPitch));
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

    // --- Arms: shoulder -> upper arm -> elbow -> lower arm -> mount/barrel ----
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const ArmPose arm = armPose(left);

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        drawPart(*this, upperArm_, bodyMaterial_,
                 partTransform(upperCenter, arm.upperPitch));

        drawPart(*this, joint_, accentMaterial_,
                 partTransform(arm.elbow, arm.lowerPitch));

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        drawPart(*this, lowerArm_, bodyMaterial_,
                 partTransform(lowerCenter, arm.lowerPitch));

        drawPart(*this, gunMount_, accentMaterial_,
                 partTransform(arm.wrist, arm.lowerPitch));

        // Barrel: a +Y cylinder laid along the forearm direction.
        const Vector3 barrelCenter = Vector3Scale(Vector3Add(arm.wrist, arm.muzzle), 0.5f);
        drawPart(*this, barrel_, accentMaterial_,
                 partTransform(barrelCenter, PI * 0.5f + arm.lowerPitch));
    }
}

void RobotRig::drawFirstPerson(const Camera3D& camera) const {
    applyMaterialColors();

    const CameraBasis basis = cameraBasis(camera);
    const Vector3 anchorWorld = Vector3Add(
        camera.position, basisPoint(basis, Vector3{0.0f, -kFpShoulderDrop, kFpForwardOffset}));
    const Matrix basisMat = basisRotation(basis);

    auto toWorld = [&](const Vector3& local) {
        return Vector3Add(anchorWorld, basisPoint(basis, Vector3Scale(local, kFpScale)));
    };

    auto drawFpPart = [&](const Mesh& mesh, const Material& material,
                          const Vector3& center, float rotationX, float rotationY) {
        const Vector3 worldCenter = toWorld(center);
        // raymath's MatrixMultiply(A, B) computes B*A; build Ry*Rx*Basis.
        const Matrix rotLocal =
            MatrixMultiply(MatrixRotateX(rotationX), MatrixRotateY(rotationY));
        const Matrix rotWorld = MatrixMultiply(rotLocal, basisMat);
        const Matrix transform = MatrixMultiply(
            MatrixMultiply(MatrixScale(kFpScale, kFpScale, kFpScale), rotWorld),
            MatrixTranslate(worldCenter.x, worldCenter.y, worldCenter.z));
        DrawMesh(mesh, material, transform);
    };

    // The viewmodel sits in front of the camera, so walls only clip it when
    // the robot hugs one; keep depth testing on (disabling it suppressed
    // DrawMesh entirely on the current driver).
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const ArmPose arm = fpArmPose(left);

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        drawFpPart(upperArm_, bodyMaterial_, upperCenter, arm.upperPitch, arm.upperYaw);
        drawFpPart(joint_, accentMaterial_, arm.elbow, arm.lowerPitch, arm.lowerYaw);

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        drawFpPart(lowerArm_, bodyMaterial_, lowerCenter, arm.lowerPitch, arm.lowerYaw);
        drawFpPart(gunMount_, accentMaterial_, arm.wrist, arm.lowerPitch, arm.lowerYaw);

        const Vector3 barrelCenter = Vector3Scale(Vector3Add(arm.wrist, arm.muzzle), 0.5f);
        drawFpPart(barrel_, accentMaterial_, barrelCenter, PI * 0.5f + arm.lowerPitch,
                   arm.lowerYaw);
    }
}

Vector3 RobotRig::muzzleWorld(bool left) const {
    return localToWorld(armPose(left).muzzle);
}

Vector3 RobotRig::viewMuzzleWorld(bool left, const Camera3D& camera) const {
    const CameraBasis basis = cameraBasis(camera);
    const Vector3 anchorWorld = Vector3Add(
        camera.position, basisPoint(basis, Vector3{0.0f, -kFpShoulderDrop, kFpForwardOffset}));
    const Vector3 muzzle = fpArmPose(left).muzzle;
    return Vector3Add(anchorWorld, basisPoint(basis, Vector3Scale(muzzle, kFpScale)));
}

float RobotRig::rayHit(const Ray& ray, float maxDist) const {
    float best = maxDist;
    bool hit = false;

    auto testObb = [&](const Vector3& centerLocal, const Vector3& half, float pitch) {
        const float t = geom::rayObb(ray.position, ray.direction, localToWorld(centerLocal),
                                     half, yaw, pitch, best);
        if (t >= 0.0f && t < best) {
            best = t;
            hit = true;
        }
    };

    // Torso and head.
    testObb(Vector3{0.0f, 2.0f, 0.0f}, Vector3{0.7f, 0.6f, 0.4f}, 0.0f);
    testObb(Vector3{0.0f, 2.9f, 0.0f}, Vector3{0.3f, 0.3f, 0.3f}, 0.0f);

    for (const int side : {-1, 1}) {
        const bool left = side < 0;

        // Thigh / shin / foot.
        const LegPose leg = legPose(left);
        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        testObb(thighCenter, Vector3{kThighWidth * 0.5f, kThighLen * 0.5f, kThighWidth * 0.5f},
                leg.thighPitch);
        testObb(shinCenter, Vector3{kShinWidth * 0.5f, kShinLen * 0.5f, kShinWidth * 0.5f},
                leg.shinPitch);
        testObb(leg.footCenter,
                Vector3{kFootWidth * 0.5f, kFootHeight * 0.5f, kFootLength * 0.5f},
                leg.footPitch);

        // Upper arm / lower arm / weapon mount.
        const ArmPose arm = armPose(left);
        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        testObb(upperCenter,
                Vector3{kUpperArmWidth * 0.5f, kUpperArmWidth * 0.5f, kUpperArmLen * 0.5f},
                arm.upperPitch);
        testObb(lowerCenter,
                Vector3{kLowerArmWidth * 0.5f, kLowerArmWidth * 0.5f, kLowerArmLen * 0.5f},
                arm.lowerPitch);
        testObb(arm.wrist, Vector3{0.15f, 0.12f, 0.12f}, arm.lowerPitch);
    }

    return hit ? best : -1.0f;
}
