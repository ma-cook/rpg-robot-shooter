#include "robot/RobotFactory.hpp"

#include "math/Geom.hpp"

RobotRig::RobotRig(const RobotColors& colors) {
    baseBody_ = ColorHex(colors.body);
    baseAccent_ = ColorHex(colors.accent);
    bodyMaterial_ = LoadMaterialDefault();
    accentMaterial_ = LoadMaterialDefault();

    // Initialize cached shield material for hit overlay
    shieldMaterial_ = LoadMaterialDefault();
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = Color{0, 255, 100, 180};
    shieldMaterialLoaded_ = true;

    thigh_ = GenMeshCube(kThighWidth, kThighLen, kThighWidth);
    shin_ = GenMeshCube(kShinWidth, kShinLen, kShinWidth);
    foot_ = GenMeshCube(kFootWidth, kFootHeight, kFootLength);
    joint_ = GenMeshCube(0.34f, 0.28f, 0.34f);
    torsoBottom_ = GenMeshCube(1.4f, kTorsoBottomHeight, 0.8f);
    torsoTop_ = GenMeshCube(1.4f, kTorsoTopHeight, 0.8f);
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
    UnloadMesh(torsoBottom_);
    UnloadMesh(torsoTop_);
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
    if (shieldMaterialLoaded_) {
        UnloadMaterial(shieldMaterial_);
        shieldMaterialLoaded_ = false;
    }
}

namespace {
/** Body group transform: translate to the feet, rotate yaw around Y. */
Matrix bodyMatrix(const RobotRig& rig) {
    return MatrixMultiply(
        MatrixRotateY(rig.yaw),
        MatrixTranslate(rig.position.x, rig.position.y, rig.position.z));
}

/** Pelvis group transform: same, but rotating by pelvisYaw (lower torso + legs). */
Matrix pelvisMatrix(const RobotRig& rig) {
    return MatrixMultiply(
        MatrixRotateY(rig.pelvisYaw),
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
              const Matrix& local, const Matrix& group) {
    DrawMesh(mesh, material, MatrixMultiply(local, group));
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

Vector3 RobotRig::localToWorldPelvis(const Vector3& local) const {
    return Vector3Add(position, Vector3RotateByAxisAngle(local, Vector3{0.0f, 1.0f, 0.0f}, pelvisYaw));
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

void RobotRig::poseWalk(float phase, float dt) {
    const float swing = std::sin(phase) * kWalkHipAmplitude;

    // Knees bend during the forward swing (opposite legs, half a cycle apart).
    const float kneeLeft = std::max(0.0f, -std::cos(phase)) * kWalkKneeAmplitude;
    const float kneeRight = std::max(0.0f, std::cos(phase)) * kWalkKneeAmplitude;

    // Destroyed legs never swing: they ease back to the neutral vertical pose
    // (same settle curve as settleWalk) and stay there.
    const float settle = 1.0f - std::exp(-kWalkSettleRate * dt);
    if (legDestroyed[0]) {
        legLeftX += -legLeftX * settle;
        kneeLeftX += -kneeLeftX * settle;
    } else {
        legLeftX = swing;
        kneeLeftX = kneeLeft;
    }
    if (legDestroyed[1]) {
        legRightX += -legRightX * settle;
        kneeRightX += -kneeRightX * settle;
    } else {
        legRightX = -swing;
        kneeRightX = kneeRight;
    }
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

void RobotRig::drawParts(const Matrix& body, const Matrix& pelvis,
                         const Material* overrideMaterial, float scale) const {
    const Material& bodyMat = overrideMaterial != nullptr ? *overrideMaterial : bodyMaterial_;
    const Material& accentMat =
        overrideMaterial != nullptr ? *overrideMaterial : accentMaterial_;
    const Matrix partScale = MatrixScale(scale, scale, scale);

    auto part = [&](const Vector3& center, float rotationX) {
        return MatrixMultiply(partScale, partTransform(center, rotationX));
    };
    auto placed = [&](const Vector3& center) {
        return MatrixMultiply(partScale, MatrixTranslate(center.x, center.y, center.z));
    };

    // --- Legs (pelvis space): hip -> thigh -> knee -> shin -> level foot ------
    // Destroyed legs stay visible, frozen at their eased neutral pose.
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const LegPose leg = legPose(left);

        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        drawPart(*this, thigh_, bodyMat, part(thighCenter, leg.thighPitch), pelvis);

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        drawPart(*this, shin_, bodyMat, part(shinCenter, leg.shinPitch), pelvis);

        drawPart(*this, joint_, accentMat, part(leg.knee, leg.shinPitch), pelvis);
        drawPart(*this, foot_, accentMat, part(leg.footCenter, leg.footPitch), pelvis);
    }

    // --- Lower torso (pelvis space) -------------------------------------------
    drawPart(*this, torsoBottom_, bodyMat, placed(Vector3{0.0f, kTorsoBottomY, 0.0f}), pelvis);

    // --- Upper torso / chest / head / visor (body space) ----------------------
    drawPart(*this, torsoTop_, bodyMat, placed(Vector3{0.0f, kTorsoTopY, 0.0f}), body);
    drawPart(*this, chest_, accentMat,
             placed(Vector3{0.0f, kLegHeight + kTorsoBottomHeight + 0.3f, 0.4f + 0.03f}), body);
    const float headY = kLegHeight + 1.2f + 0.3f;  // == kRobotEyeHeight
    drawPart(*this, head_, bodyMat, placed(Vector3{0.0f, headY, 0.0f}), body);
    drawPart(*this, visor_, accentMat, placed(Vector3{0.0f, headY + 0.02f, 0.33f}), body);

    // --- Shoulder pads (above the pivots; they do not rotate with the arms) --
    for (const int side : {-1, 1}) {
        drawPart(*this, pad_, bodyMat,
                 placed(Vector3{static_cast<float>(side) * kShoulderX, kShoulderY + 0.18f,
                                kShoulderZ}),
                 body);
    }

    // --- Arms (body space): shoulder -> upper arm -> elbow -> lower arm -------
    // Destroyed arms are gone: they shattered into debris when they died.
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        if (armDestroyed[left ? 0 : 1]) continue;
        const ArmPose arm = armPose(left);

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        drawPart(*this, upperArm_, bodyMat, part(upperCenter, arm.upperPitch), body);

        drawPart(*this, joint_, accentMat, part(arm.elbow, arm.lowerPitch), body);

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        drawPart(*this, lowerArm_, bodyMat, part(lowerCenter, arm.lowerPitch), body);

        drawPart(*this, gunMount_, accentMat, part(arm.wrist, arm.lowerPitch), body);

        // Barrel: a +Y cylinder laid along the forearm direction.
        const Vector3 barrelCenter = Vector3Scale(Vector3Add(arm.wrist, arm.muzzle), 0.5f);
        drawPart(*this, barrel_, accentMat, part(barrelCenter, PI * 0.5f + arm.lowerPitch),
                 body);
    }
}

void RobotRig::drawRobotPieces(const Matrix& body, const Matrix& pelvis) const {
    drawParts(body, pelvis, nullptr, 1.0f);
}

void RobotRig::draw() const {
    applyMaterialColors();
    if (!visible) return;

    const Matrix body = bodyMatrix(*this);
    const Matrix pelvis = pelvisMatrix(*this);

    drawRobotPieces(body, pelvis);

    if (shieldFlashTimer > 0.0f) {
        drawShieldOverlay(body, pelvis);
    }
}

void RobotRig::drawShieldOverlay(const Matrix& body, const Matrix& pelvis) const {
    const float intensity = std::max(
        0.0f, std::min(1.0f, shieldFlashTimer / kShieldFlashDuration));
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        Color{70, 255, 130, static_cast<unsigned char>(180.0f * intensity)};

    drawParts(body, pelvis, &shieldMaterial_, kShieldOverlayScale);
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
    // DrawMesh entirely on the current driver). Destroyed arms are not drawn.
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        if (armDestroyed[left ? 0 : 1]) continue;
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

Vector3 RobotRig::armBurstPoint(bool left) const {
    const ArmPose arm = armPose(left);
    return localToWorld(Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f));
}

Vector3 RobotRig::viewMuzzleWorld(bool left, const Camera3D& camera) const {
    const CameraBasis basis = cameraBasis(camera);
    const Vector3 anchorWorld = Vector3Add(
        camera.position, basisPoint(basis, Vector3{0.0f, -kFpShoulderDrop, kFpForwardOffset}));
    const Vector3 muzzle = fpArmPose(left).muzzle;
    return Vector3Add(anchorWorld, basisPoint(basis, Vector3Scale(muzzle, kFpScale)));
}

float RobotRig::rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const {
    float best = maxDist;
    bool hit = false;
    RobotPart hitPart = RobotPart::None;

    auto testObb = [&](const Vector3& centerLocal, const Vector3& half, float pitch,
                       RobotPart part, bool pelvisSpace) {
        const Vector3 centerWorld =
            pelvisSpace ? localToWorldPelvis(centerLocal) : localToWorld(centerLocal);
        const float spaceYaw = pelvisSpace ? pelvisYaw : yaw;
        const float t = geom::rayObb(ray.position, ray.direction, centerWorld, half, spaceYaw,
                                     pitch, best);
        if (t >= 0.0f && t < best) {
            best = t;
            hit = true;
            hitPart = part;
        }
    };

    // Torso halves (one shared Torso section) and head. The lower half is in
    // pelvis space so it tracks the pelvis twist.
    testObb(Vector3{0.0f, kTorsoTopY, 0.0f}, Vector3{0.7f, kTorsoTopHeight * 0.5f, 0.4f}, 0.0f,
            RobotPart::Torso, false);
    testObb(Vector3{0.0f, kTorsoBottomY, 0.0f},
            Vector3{0.7f, kTorsoBottomHeight * 0.5f, 0.4f}, 0.0f, RobotPart::Torso, true);
    testObb(Vector3{0.0f, 2.9f, 0.0f}, Vector3{0.3f, 0.3f, 0.3f}, 0.0f, RobotPart::Head, false);

    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const RobotPart legPart = left ? RobotPart::LegL : RobotPart::LegR;

        // Thigh / shin / foot (pelvis space).
        const LegPose leg = legPose(left);
        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        testObb(thighCenter, Vector3{kThighWidth * 0.5f, kThighLen * 0.5f, kThighWidth * 0.5f},
                leg.thighPitch, legPart, true);
        testObb(shinCenter, Vector3{kShinWidth * 0.5f, kShinLen * 0.5f, kShinWidth * 0.5f},
                leg.shinPitch, legPart, true);
        testObb(leg.footCenter,
                Vector3{kFootWidth * 0.5f, kFootHeight * 0.5f, kFootLength * 0.5f},
                leg.footPitch, legPart, true);

        // Upper arm / lower arm / weapon mount (body space). Destroyed arms
        // shattered away: they no longer block beams.
        if (armDestroyed[left ? 0 : 1]) continue;
        const RobotPart armPart = left ? RobotPart::ArmL : RobotPart::ArmR;
        const ArmPose arm = armPose(left);
        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        testObb(upperCenter,
                Vector3{kUpperArmWidth * 0.5f, kUpperArmWidth * 0.5f, kUpperArmLen * 0.5f},
                arm.upperPitch, armPart, false);
        testObb(lowerCenter,
                Vector3{kLowerArmWidth * 0.5f, kLowerArmWidth * 0.5f, kLowerArmLen * 0.5f},
                arm.lowerPitch, armPart, false);
        testObb(arm.wrist, Vector3{0.15f, 0.12f, 0.12f}, arm.lowerPitch, armPart, false);
    }

    if (hit && partOut != nullptr) *partOut = hitPart;
    return hit ? best : -1.0f;
}
