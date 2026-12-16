#include "robot/RobotFactory.hpp"

#include "math/Geom.hpp"

RobotRig::RobotRig(const RobotColors& colors) {
    baseBody_ = ColorHex(colors.body);
    baseAccent_ = ColorHex(colors.accent);
    bodyMaterial_ = LoadMaterialDefault();
    defaultShader_ = bodyMaterial_.shader;
    accentMaterial_ = LoadMaterialDefault();

    // Initialize cached shield material for hit overlay
    shieldMaterial_ = LoadMaterialDefault();
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = Color{0, 255, 100, 180};
    shieldMaterialLoaded_ = true;

    // Core body parts with new proportions
    thigh_ = GenMeshCube(kThighWidth, kThighLen, kThighWidth);
    shin_ = GenMeshCube(kShinWidth, kShinLen, kShinWidth);
    foot_ = GenMeshCube(kFootWidth, kFootHeight, kFootLength);
    joint_ = GenMeshCube(0.38f, 0.32f, 0.38f);  // larger joint
    torsoBottom_ = GenMeshCube(kTorsoWidth, kTorsoBottomHeight, kTorsoDepth);
    torsoTop_ = GenMeshCube(kTorsoTopWidth, kTorsoTopHeight, kTorsoTopDepth);
    head_ = GenMeshCube(0.55f, 0.55f, 0.55f);  // slightly smaller head
    visor_ = GenMeshCube(0.38f, 0.12f, 0.05f);  // more helmet-like visor
    chest_ = GenMeshCube(0.65f, 0.45f, 0.05f);  // chest display panel
    pad_ = GenMeshCube(0.45f, 0.16f, 0.45f);    // shoulder pads
    upperArm_ = GenMeshCube(kUpperArmWidth, kUpperArmWidth, kUpperArmLen);
    lowerArm_ = GenMeshCube(kLowerArmWidth, kLowerArmWidth, kLowerArmLen);
    gunMount_ = GenMeshCube(0.32f, 0.26f, 0.26f);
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

    // --- Detail meshes for industrial/mech aesthetic ---
    // Torso panel lines (horizontal recessed panels)
    torsoPanel1_ = GenMeshCube(kTorsoWidth * 0.95f, 0.03f, kTorsoDepth * 1.02f);
    torsoPanel2_ = GenMeshCube(kTorsoWidth * 0.95f, 0.03f, kTorsoDepth * 1.02f);
    torsoPanel3_ = GenMeshCube(kTorsoWidth * 0.95f, 0.03f, kTorsoDepth * 1.02f);
    torsoPanel4_ = GenMeshCube(kTorsoTopWidth * 0.95f, 0.03f, kTorsoTopDepth * 1.02f);
    torsoPanel5_ = GenMeshCube(kTorsoTopWidth * 0.95f, 0.03f, kTorsoTopDepth * 1.02f);
    torsoPanel6_ = GenMeshCube(kTorsoTopWidth * 0.95f, 0.03f, kTorsoTopDepth * 1.02f);

    // Abdominal vents (front of lower torso)
    vent1_ = GenMeshCube(0.08f, 0.08f, 0.04f);
    vent2_ = GenMeshCube(0.08f, 0.08f, 0.04f);
    vent3_ = GenMeshCube(0.08f, 0.08f, 0.04f);
    vent4_ = GenMeshCube(0.08f, 0.08f, 0.04f);
    vent5_ = GenMeshCube(0.08f, 0.08f, 0.04f);
    vent6_ = GenMeshCube(0.08f, 0.08f, 0.04f);

    // Shoulder armor plates
    shoulderPlateL_ = GenMeshCube(0.12f, 0.35f, 0.45f);
    shoulderPlateR_ = GenMeshCube(0.12f, 0.35f, 0.45f);

    // Elbow joint details (hydraulic pistons)
    elbowPiston1_ = GenMeshCylinder(0.025f, 0.18f, 8);
    elbowPiston2_ = GenMeshCylinder(0.025f, 0.18f, 8);
    elbowJoint_ = GenMeshCube(0.34f, 0.12f, 0.34f);

    // Knee joint details (articulated armor + pistons)
    kneePiston1_ = GenMeshCylinder(0.03f, 0.22f, 8);
    kneePiston2_ = GenMeshCylinder(0.03f, 0.22f, 8);
    kneeArmor_ = GenMeshCube(0.40f, 0.18f, 0.38f);

    // Ankle actuators
    ankleActuator_ = GenMeshCube(0.12f, 0.15f, 0.10f);

    // Hip servos
    hipServo_ = GenMeshCube(0.15f, 0.12f, 0.15f);

    // Cable bundles (inner thighs/arms)
    cableThigh_ = GenMeshCylinder(0.018f, kThighLen * 0.8f, 6);
    cableShin_ = GenMeshCylinder(0.015f, kShinLen * 0.8f, 6);
    cableUpperArm_ = GenMeshCylinder(0.018f, kUpperArmLen * 0.8f, 6);
    cableLowerArm_ = GenMeshCylinder(0.015f, kLowerArmLen * 0.8f, 6);

    // Chest display panel
    chestDisplay_ = GenMeshCube(0.25f, 0.15f, 0.03f);

    // Backpack unit
    backpack_ = GenMeshCube(0.45f, 0.35f, 0.20f);

    // Head helmet details - side vents
    helmetVentL_ = GenMeshCube(0.04f, 0.25f, 0.03f);
    helmetVentR_ = GenMeshCube(0.04f, 0.25f, 0.03f);

    // Center visor strips (vertical)
    visorStrip1_ = GenMeshCube(0.02f, 0.40f, 0.02f);
    visorStrip2_ = GenMeshCube(0.02f, 0.40f, 0.02f);

    // Center visor strips (horizontal)
    visorStrip3_ = GenMeshCube(0.30f, 0.02f, 0.02f);

    // Center torso vertical seam
    torsoSeam_ = GenMeshCube(0.02f, kTorsoTopHeight * 0.9f, 0.03f);

    // Barrel vents
    barrelVent1_ = GenMeshCylinder(0.03f, 0.04f, 8);
    barrelVent2_ = GenMeshCylinder(0.03f, 0.04f, 8);

    // Center torso panels (vertical)
    torsoSidePanel1_ = GenMeshCube(0.025f, kTorsoTopHeight * 0.7f, kTorsoTopDepth * 1.02f);
    torsoSidePanel2_ = GenMeshCube(0.025f, kTorsoBottomHeight * 0.7f, kTorsoDepth * 1.02f);

    // Center torso panels (horizontal)
    torsoHPanel1_ = GenMeshCube(kTorsoTopWidth * 0.95f, 0.025f, kTorsoTopDepth * 1.02f);
    torsoHPanel2_ = GenMeshCube(kTorsoWidth * 0.95f, 0.025f, kTorsoDepth * 1.02f);

    // Center torso bottom vent row
    torsoBottomVent1_ = GenMeshCube(0.06f, 0.06f, 0.03f);
    torsoBottomVent2_ = GenMeshCube(0.06f, 0.06f, 0.03f);
    torsoBottomVent3_ = GenMeshCube(0.06f, 0.06f, 0.03f);
    torsoBottomVent4_ = GenMeshCube(0.06f, 0.06f, 0.03f);

    // Cylinder vents (rotate to horizontal)
    for (int i = 0; i < elbowPiston1_.vertexCount; i++) {
        elbowPiston1_.vertices[i * 3 + 1] -= 0.18f * 0.5f;
        elbowPiston2_.vertices[i * 3 + 1] -= 0.18f * 0.5f;
    }
    if (elbowPiston1_.vboId != nullptr) {
        UpdateMeshBuffer(elbowPiston1_, 0, elbowPiston1_.vertices,
                         elbowPiston1_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
        UpdateMeshBuffer(elbowPiston2_, 0, elbowPiston2_.vertices,
                         elbowPiston2_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < kneePiston1_.vertexCount; i++) {
        kneePiston1_.vertices[i * 3 + 1] -= 0.22f * 0.5f;
        kneePiston2_.vertices[i * 3 + 1] -= 0.22f * 0.5f;
    }
    if (kneePiston1_.vboId != nullptr) {
        UpdateMeshBuffer(kneePiston1_, 0, kneePiston1_.vertices,
                         kneePiston1_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
        UpdateMeshBuffer(kneePiston2_, 0, kneePiston2_.vertices,
                         kneePiston2_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableThigh_.vertexCount; i++) {
        cableThigh_.vertices[i * 3 + 1] -= kThighLen * 0.8f * 0.5f;
    }
    if (cableThigh_.vboId != nullptr) {
        UpdateMeshBuffer(cableThigh_, 0, cableThigh_.vertices,
                         cableThigh_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableShin_.vertexCount; i++) {
        cableShin_.vertices[i * 3 + 1] -= kShinLen * 0.8f * 0.5f;
    }
    if (cableShin_.vboId != nullptr) {
        UpdateMeshBuffer(cableShin_, 0, cableShin_.vertices,
                         cableShin_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableUpperArm_.vertexCount; i++) {
        cableUpperArm_.vertices[i * 3 + 1] -= kUpperArmLen * 0.8f * 0.5f;
    }
    if (cableUpperArm_.vboId != nullptr) {
        UpdateMeshBuffer(cableUpperArm_, 0, cableUpperArm_.vertices,
                         cableUpperArm_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableLowerArm_.vertexCount; i++) {
        cableLowerArm_.vertices[i * 3 + 1] -= kLowerArmLen * 0.8f * 0.5f;
    }
    if (cableLowerArm_.vboId != nullptr) {
        UpdateMeshBuffer(cableLowerArm_, 0, cableLowerArm_.vertices,
                         cableLowerArm_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }
}

RobotRig::~RobotRig() { unload(); }

void RobotRig::setShader(const Shader& shader) {
    bodyMaterial_.shader = shader;
    accentMaterial_.shader = shader;
    shieldMaterial_.shader = shader;
}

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

    // Detail meshes (unload each exactly once)
    UnloadMesh(torsoPanel1_); UnloadMesh(torsoPanel2_); UnloadMesh(torsoPanel3_);
    UnloadMesh(torsoPanel4_); UnloadMesh(torsoPanel5_); UnloadMesh(torsoPanel6_);
    UnloadMesh(vent1_); UnloadMesh(vent2_); UnloadMesh(vent3_);
    UnloadMesh(vent4_); UnloadMesh(vent5_); UnloadMesh(vent6_);
    UnloadMesh(shoulderPlateL_); UnloadMesh(shoulderPlateR_);
    UnloadMesh(elbowPiston1_); UnloadMesh(elbowPiston2_); UnloadMesh(elbowJoint_);
    UnloadMesh(kneePiston1_); UnloadMesh(kneePiston2_); UnloadMesh(kneeArmor_);
    UnloadMesh(ankleActuator_); UnloadMesh(hipServo_);
    UnloadMesh(cableThigh_); UnloadMesh(cableShin_); UnloadMesh(cableUpperArm_); UnloadMesh(cableLowerArm_);
    UnloadMesh(chestDisplay_); UnloadMesh(backpack_);
    UnloadMesh(helmetVentL_); UnloadMesh(helmetVentR_);
    UnloadMesh(visorStrip1_); UnloadMesh(visorStrip2_); UnloadMesh(visorStrip3_);
    UnloadMesh(torsoSeam_); UnloadMesh(barrelVent1_); UnloadMesh(barrelVent2_);
    UnloadMesh(torsoSidePanel1_); UnloadMesh(torsoSidePanel2_);
    UnloadMesh(torsoHPanel1_); UnloadMesh(torsoHPanel2_);
    UnloadMesh(torsoBottomVent1_); UnloadMesh(torsoBottomVent2_);
    UnloadMesh(torsoBottomVent3_); UnloadMesh(torsoBottomVent4_);

    // All rig materials may reference a shared external lighting shader.
    // Restore raylib's default shader so UnloadMaterial does not unload the
    // shared lighting shader several times.
    bodyMaterial_.shader = defaultShader_;
    accentMaterial_.shader = defaultShader_;
    UnloadMaterial(bodyMaterial_);
    UnloadMaterial(accentMaterial_);
    if (shieldMaterialLoaded_) {
        shieldMaterial_.shader = defaultShader_;
        UnloadMaterial(shieldMaterial_);
        shieldMaterialLoaded_ = false;
    }
}

namespace {
/**
 * Upper-body group transform: translate to the feet, rotate yaw around Y,
 * then apply the walk swagger — a lateral sway + vertical bob offset in the
 * yawed body frame and a roll about the body's forward axis. Only the upper
 * torso/head/arms use this; the pelvis/legs stay planted so the swagger reads
 * as torso motion. Composition (column vectors): T · Ry · Tsway · Rz.
 */
Matrix swaggerBodyMatrix(const RobotRig& rig) {
    const Vector3 base = Vector3{rig.position.x, rig.position.y + rig.visualYOffset,
                                 rig.position.z};
    Matrix m = MatrixRotateZ(rig.swaggerRoll);
    m = MatrixMultiply(m, MatrixTranslate(rig.swaggerSway, rig.swaggerBob, 0.0f));
    m = MatrixMultiply(m, MatrixRotateY(rig.yaw));
    m = MatrixMultiply(m, MatrixTranslate(base.x, base.y, base.z));
    return m;
}

/** Pelvis group transform: same, but rotating by pelvisYaw (lower torso + legs). */
Matrix pelvisMatrix(const RobotRig& rig) {
    return MatrixMultiply(
        MatrixRotateY(rig.pelvisYaw),
        MatrixTranslate(rig.position.x, rig.position.y + rig.visualYOffset, rig.position.z));
}

/**
 * Part transform: rotate the part about its own origin, then place its center
 * at `center` in group space (raymath's multiply is reversed: T * R).
 * `rotationZ` (default 0) splays the part laterally after the X pitch —
 * matches legPose's abduction composition (Rz applied outside Rx).
 */
Matrix partTransform(const Vector3& center, float rotationX, float rotationZ = 0.0f) {
    Matrix m = MatrixRotateX(rotationX);
    if (rotationZ != 0.0f) {
        m = MatrixMultiply(m, MatrixRotateZ(rotationZ));
    }
    return MatrixMultiply(m, MatrixTranslate(center.x, center.y, center.z));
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

/**
 * Camera-space first-person frame shared by drawFirstPerson and
 * viewMuzzleWorld so the drawn arms and the bolt origins stay exact: the
 * anchor includes the walk-swagger offset and `roll` is the matching view
 * roll applied about the anchor.
 */
struct FpFrame {
    CameraBasis basis;
    float roll = 0.0f;  // view-space roll (radians)
    Vector3 anchorWorld{};
};

FpFrame fpFrame(const RobotRig& rig, const Camera3D& camera) {
    FpFrame frame;
    frame.basis = cameraBasis(camera);
    frame.roll = rig.fpViewRoll();
    frame.anchorWorld = Vector3Add(camera.position,
                                   basisPoint(frame.basis, rig.fpAnchorLocal()));
    return frame;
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
    // Upper-body space: roll about local Z, then the swagger sway/bob offset
    // (both body-local), then the yaw rotation — mirrors swaggerBodyMatrix so
    // muzzles, burst points and hit-box centers track the drawn swagger.
    const Vector3 rolled = Vector3RotateByAxisAngle(local, Vector3{0.0f, 0.0f, 1.0f},
                                                    swaggerRoll);
    const Vector3 swayed = Vector3Add(rolled, Vector3{swaggerSway, swaggerBob, 0.0f});
    return Vector3Add(Vector3{position.x, position.y + visualYOffset, position.z},
                      Vector3RotateByAxisAngle(swayed, Vector3{0.0f, 1.0f, 0.0f}, yaw));
}

Vector3 RobotRig::localToWorldPelvis(const Vector3& local) const {
    return Vector3Add(Vector3{position.x, position.y + visualYOffset, position.z},
                      Vector3RotateByAxisAngle(local, Vector3{0.0f, 1.0f, 0.0f}, pelvisYaw));
}

float RobotRig::shoulderElevation() const {
    const float elevation = armAimPitch - kHipDroop * (1.0f - armRaise);
    return std::max(-kMaxShoulderElev, std::min(kMaxShoulderElev, elevation));
}

float RobotRig::crouchPoseAmount() const {
    return std::max(jumpCrouch, crouchBlend) * (1.0f - jumpAirborne);
}

RobotRig::LegPose RobotRig::legPose(bool left) const {
    LegPose pose;
    const float side = left ? -1.0f : 1.0f;
    const Vector3 xAxis{1.0f, 0.0f, 0.0f};
    const Vector3 zAxis{0.0f, 0.0f, 1.0f};
    const Vector3 down{0.0f, -1.0f, 0.0f};

    const float walkThigh = left ? legLeftX : legRightX;
    const float walkKnee = left ? kneeLeftX : kneeRightX;
    float thighPitch = walkThigh + poseThighOffset_;
    float kneeFlex = std::max(0.0f, walkKnee + poseKneeOffset_);

    // Dash lunge (blends over the walk pose): the front leg reaches forward
    // with a slightly bent knee while the back leg trails almost straight,
    // its toe angled down against the ground. Destroyed legs keep their
    // frozen neutral pose.
    const int legIndex = left ? 0 : 1;
    if (dashBlend > 0.001f && !legDestroyed[legIndex]) {
        const float dashThigh = left ? kDashFrontThigh : kDashBackThigh;
        const float dashKnee = left ? kDashFrontKnee : kDashBackKnee;
        thighPitch += (dashThigh - thighPitch) * dashBlend;
        kneeFlex += (dashKnee - kneeFlex) * dashBlend;
    }
    pose.thighPitch = thighPitch;
    pose.shinPitch = thighPitch + kneeFlex;

    // Lateral (Z) abduction for the aiming side-step shuffle, applied in the
    // pelvis frame after the X pitch (outermost): the pitched leg splays out
    // sideways, and the knee flex lifts the stepping foot.
    pose.abduct = left ? legLeftZ : legRightZ;

    pose.hip = Vector3{side * kLegOffsetX, kLegHeight, 0.0f};
    const Vector3 thighDir = Vector3RotateByAxisAngle(
        Vector3RotateByAxisAngle(down, xAxis, pose.thighPitch), zAxis, pose.abduct);
    const Vector3 shinDir = Vector3RotateByAxisAngle(
        Vector3RotateByAxisAngle(down, xAxis, pose.shinPitch), zAxis, pose.abduct);
    pose.knee = Vector3Add(pose.hip, Vector3Scale(thighDir, kThighLen));
    pose.ankle = Vector3Add(pose.knee, Vector3Scale(shinDir, kShinLen));

    // The foot stays level (parallel to the ground) regardless of leg bend,
    // but the dash trails the back foot with the toe angled to the ground.
    pose.footPitch = 0.0f;
    if (dashBlend > 0.001f && !legDestroyed[legIndex] && !left) {
        pose.footPitch = kDashBackFootPitch * dashBlend;
    }
    pose.footCenter = Vector3Add(
        pose.ankle, Vector3RotateByAxisAngle(Vector3{0.0f, -kFootHeight * 0.5f, kFootForward},
                                             zAxis, pose.abduct));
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

void RobotRig::poseWalk(float phase, float dt, float aimBlend) {
    const float crouch = crouchPoseAmount();
    const float swingScale = 1.0f - kCrouchWalkAmplitudeScale * crouch;
    aimBlend = std::max(0.0f, std::min(1.0f, aimBlend));
    const float hipBlend = 1.0f - aimBlend;  // forward-gait + swagger weight

    // Forward gait (fades out as the aim blend takes over).
    const float swing = std::sin(phase) * kWalkHipAmplitude * swingScale * hipBlend;

    // Knees bend during the forward swing (opposite legs, half a cycle apart).
    const float kneeLeftF =
        std::max(0.0f, -std::cos(phase)) * kWalkKneeAmplitude * swingScale * hipBlend;
    const float kneeRightF =
        std::max(0.0f, std::cos(phase)) * kWalkKneeAmplitude * swingScale * hipBlend;

    // Side-step shuffle (aiming gait, pelvis frame): the leading leg splays
    // out laterally (left leg out while sin > 0, right while sin < 0) and the
    // knee lifts the stepping foot; out-and-in alternation reads as a shuffle.
    const float stepAmp = kSideStepAbduction * swingScale;
    const float stepLeft = std::max(0.0f, std::sin(phase)) * stepAmp * aimBlend;
    const float stepRight = std::max(0.0f, -std::sin(phase)) * stepAmp * aimBlend;
    const float liftLeft = std::max(0.0f, std::sin(phase)) * kSideStepKneeLift *
                           swingScale * aimBlend;
    const float liftRight = std::max(0.0f, -std::sin(phase)) * kSideStepKneeLift *
                            swingScale * aimBlend;

    // Walk swagger (upper body + aim sway): strongest at a normal walk,
    // reduced by crouch, suppressed to zero by aiming.
    const float swaggerScale = hipBlend * swingScale;
    swaggerRoll = std::sin(phase) * kSwaggerRoll * swaggerScale;
    swaggerSway = std::sin(phase) * kSwaggerSway * swaggerScale;
    swaggerBob = -std::abs(std::cos(phase)) * kSwaggerBob * swaggerScale;
    swaggerAimYaw = std::sin(phase) * kSwaggerAimYaw * swaggerScale;
    swaggerAimPitch = std::sin(phase * 2.0f) * kSwaggerAimPitch * swaggerScale;

    // Destroyed legs never swing: they ease back to the neutral vertical pose
    // (same settle curve as settleWalk) and stay there.
    const float settle = 1.0f - std::exp(-kWalkSettleRate * dt);
    if (legDestroyed[0]) {
        legLeftX += -legLeftX * settle;
        kneeLeftX += -kneeLeftX * settle;
        legLeftZ += -legLeftZ * settle;
    } else {
        legLeftX = swing;
        kneeLeftX = kneeLeftF + liftLeft;
        legLeftZ = -stepLeft;
    }
    if (legDestroyed[1]) {
        legRightX += -legRightX * settle;
        kneeRightX += -kneeRightX * settle;
        legRightZ += -legRightZ * settle;
    } else {
        legRightX = -swing;
        kneeRightX = kneeRightF + liftRight;
        legRightZ = stepRight;
    }
}

void RobotRig::settleWalk(float dt) {
    const float settle = 1.0f - std::exp(-kWalkSettleRate * dt);
    legLeftX += -legLeftX * settle;
    legRightX += -legRightX * settle;
    kneeLeftX += -kneeLeftX * settle;
    kneeRightX += -kneeRightX * settle;
    legLeftZ += -legLeftZ * settle;
    legRightZ += -legRightZ * settle;
    swaggerRoll += -swaggerRoll * settle;
    swaggerSway += -swaggerSway * settle;
    swaggerBob += -swaggerBob * settle;
    swaggerAimYaw += -swaggerAimYaw * settle;
    swaggerAimPitch += -swaggerAimPitch * settle;
}

void RobotRig::startJumpCrouch() {
    jumpCrouch = 1.0f;
    visualYOffset = -kLegHeight * (1.0f - std::cos(kJumpCrouchBend));
}

void RobotRig::setJumpAirborne(bool airborne) { airborneTarget_ = airborne; }

void RobotRig::setJumpjetActive(bool active) { jumpjetTarget_ = active; }

void RobotRig::setCrouched(bool crouched) { crouchTarget_ = crouched; }

void RobotRig::setDashing(bool dashing) { dashTarget_ = dashing; }

void RobotRig::triggerLanding() {
    jumpCrouch = 1.0f;
    jumpAirborne = 0.0f;
    jumpjetBlend = 0.0f;
    airborneTarget_ = false;
    jumpjetTarget_ = false;
    visualYOffset = -kLegHeight * (1.0f - std::cos(kJumpCrouchBend));
}

void RobotRig::updateJumpAnimation(float dt) {
    const float airTarget = airborneTarget_ ? 1.0f : 0.0f;
    const float jetTarget = jumpjetTarget_ ? 1.0f : 0.0f;
    const float stanceTarget = crouchTarget_ ? 1.0f : 0.0f;
    const float dashTarget = dashTarget_ ? 1.0f : 0.0f;
    jumpAirborne +=
        (airTarget - jumpAirborne) * (1.0f - std::exp(-kJumpAirBlendRate * dt));
    jumpjetBlend +=
        (jetTarget - jumpjetBlend) * (1.0f - std::exp(-kJumpjetBlendRate * dt));
    crouchBlend +=
        (stanceTarget - crouchBlend) * (1.0f - std::exp(-kCrouchBlendRate * dt));
    // The dash stance snaps in fast and eases back out when it ends.
    dashBlend += (dashTarget - dashBlend) *
                 (1.0f - std::exp(-(dashTarget_ ? kDashBlendInRate : kDashBlendOutRate) * dt));
    jumpCrouch = std::max(0.0f, jumpCrouch - kJumpCrouchDecay * dt);
    // Grounded crouch only: both the Space launch crouch and the held C stance
    // fade out as the robot leaves the ground, so mid-air jet input never
    // produces a crouch pose. Bending the knees shortens both legs by
    // kLegHeight * (1 - cos(angle)); lowering the rig by the same amount
    // keeps the feet planted while the torso and camera drop. The dash lunge
    // adds the same style of small dip, grounded only (an airborne dash keeps
    // the lunge in the legs without lowering the rig).
    const float crouchAngle = kJumpCrouchBend * crouchPoseAmount();
    const float dashAngle = kDashCrouchBend * dashBlend * (1.0f - jumpAirborne);
    visualYOffset = -kLegHeight * (1.0f - std::cos(crouchAngle)) -
                    kLegHeight * (1.0f - std::cos(dashAngle));
}

void RobotRig::poseJump() {
    const float crouchAngle = kJumpCrouchBend * crouchPoseAmount();
    poseThighOffset_ = -crouchAngle;
    poseKneeOffset_ = crouchAngle * 2.0f;

    const float air = jumpAirborne * (1.0f - 0.55f * jumpjetBlend);
    poseThighOffset_ -= kJumpAirTuck * air;
    poseKneeOffset_ += kJumpAirKnee * air;

    const float jet = jumpjetBlend;
    poseThighOffset_ += 0.12f * jet;
    poseKneeOffset_ = std::max(0.0f, poseKneeOffset_ - 0.24f * jet);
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

    auto part = [&](const Vector3& center, float rotationX, float rotationZ = 0.0f) {
        return MatrixMultiply(partScale, partTransform(center, rotationX, rotationZ));
    };
    auto placed = [&](const Vector3& center) {
        return MatrixMultiply(partScale, MatrixTranslate(center.x, center.y, center.z));
    };

    // Detail material (darker accent for mechanical details)
    Material detailMat = accentMaterial_;
    detailMat.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x3a4560);  // darker steel blue

    // Vent material (dark grey for vents)
    Material ventMat = accentMaterial_;
    ventMat.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x1a1f2e);

    // Cable material (accent color)
    Material cableMat = accentMaterial_;
    cableMat.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x4da3ff);

    // Hydraulic piston material (metallic)
    Material pistonMat = accentMaterial_;
    pistonMat.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x7a8a9a);

    // --- Legs (pelvis space): hip -> thigh -> knee -> shin -> level foot ------
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const LegPose leg = legPose(left);
        const float sideF = left ? -1.0f : 1.0f;

        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        drawPart(*this, thigh_, bodyMat, part(thighCenter, leg.thighPitch, leg.abduct), pelvis);

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        drawPart(*this, shin_, bodyMat, part(shinCenter, leg.shinPitch, leg.abduct), pelvis);

        drawPart(*this, joint_, accentMat, part(leg.knee, leg.shinPitch, leg.abduct), pelvis);
        drawPart(*this, foot_, accentMat, part(leg.footCenter, leg.footPitch, leg.abduct), pelvis);

        // Hip servo
        drawPart(*this, hipServo_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(leg.hip.x, leg.hip.y - 0.08f, leg.hip.z)),
                 pelvis);

        // Thigh cable
        const Vector3 thighCableCenter{sideF * (kLegOffsetX - 0.08f), thighCenter.y,
                                       thighCenter.z};
        drawPart(*this, cableThigh_, cableMat,
                 part(thighCableCenter, leg.thighPitch, leg.abduct), pelvis);

        // Shin cable
        const Vector3 shinCableCenter{sideF * (kLegOffsetX - 0.06f), shinCenter.y,
                                      shinCenter.z};
        drawPart(*this, cableShin_, cableMat,
                 part(shinCableCenter, leg.shinPitch, leg.abduct), pelvis);

        // Knee armor + pistons
        const Vector3 kneePos = leg.knee;
        drawPart(*this, kneeArmor_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(kneePos.x, kneePos.y - 0.02f, kneePos.z)),
                 pelvis);
        drawPart(*this, kneePiston1_, pistonMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                               MatrixTranslate(kneePos.x - 0.08f, kneePos.y + 0.10f, kneePos.z))),
                 pelvis);
        drawPart(*this, kneePiston2_, pistonMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                               MatrixTranslate(kneePos.x + 0.08f, kneePos.y + 0.10f, kneePos.z))),
                 pelvis);

        // Ankle actuator
        drawPart(*this, ankleActuator_, detailMat,
                 MatrixMultiply(partScale,
                                MatrixTranslate(leg.footCenter.x, leg.footCenter.y - 0.05f, leg.footCenter.z + 0.20f)),
                 pelvis);
    }

    // --- Lower torso (pelvis space) -------------------------------------------
    drawPart(*this, torsoBottom_, bodyMat, placed(Vector3{0.0f, kTorsoBottomY, 0.0f}), pelvis);

    // Torso bottom panel lines
    for (int i = 0; i < 3; i++) {
        float py = kTorsoBottomY - kTorsoBottomHeight * 0.5f + (i + 1) * (kTorsoBottomHeight * 0.25f);
        const Mesh* panel = (i == 0) ? &torsoPanel1_ : (i == 1 ? &torsoPanel2_ : &torsoPanel3_);
        drawPart(*this, *panel, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.0f, py, kTorsoDepth * 0.5f + 0.02f)), pelvis);
    }

    // Torso bottom vents (front)
    float ventY = kTorsoBottomY + kTorsoBottomHeight * 0.3f;
    float ventZ = kTorsoDepth * 0.5f + 0.03f;
    float ventXPos[3] = {-kTorsoWidth * 0.25f, 0.0f, kTorsoWidth * 0.25f};
    const Mesh* vents[6] = {&vent1_, &vent2_, &vent3_, &vent4_, &vent5_, &vent6_};
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 3; col++) {
            int idx = row * 3 + col;
            float vy = ventY + row * 0.15f;
            drawPart(*this, *vents[idx], ventMat,
                     MatrixMultiply(partScale,
                                    MatrixTranslate(ventXPos[col], vy, ventZ)),
                     pelvis);
        }
    }

    // Torso bottom side panels (vertical)
    drawPart(*this, torsoSidePanel2_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(-kTorsoWidth * 0.5f - 0.02f, kTorsoBottomY, 0.0f)), pelvis);

    // Torso bottom horizontal panels
    drawPart(*this, torsoHPanel2_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(0.0f, kTorsoBottomY - 0.08f, kTorsoDepth * 0.5f + 0.02f)), pelvis);

    // Torso bottom vent row (front)
    float tbVentY = kTorsoBottomY - kTorsoBottomHeight * 0.5f + 0.05f;
    drawPart(*this, torsoBottomVent1_, ventMat,
             MatrixMultiply(partScale, MatrixTranslate(-0.35f, tbVentY, ventZ)), pelvis);
    drawPart(*this, torsoBottomVent2_, ventMat,
             MatrixMultiply(partScale, MatrixTranslate(0.35f, tbVentY, ventZ)), pelvis);
    drawPart(*this, torsoBottomVent3_, ventMat,
             MatrixMultiply(partScale, MatrixTranslate(-0.35f, tbVentY - 0.12f, ventZ)), pelvis);
    drawPart(*this, torsoBottomVent4_, ventMat,
             MatrixMultiply(partScale, MatrixTranslate(0.35f, tbVentY - 0.12f, ventZ)), pelvis);

    // --- Upper torso / chest / head / visor (body space) ----------------------
    drawPart(*this, torsoTop_, bodyMat, placed(Vector3{0.0f, kTorsoTopY, 0.0f}), body);

    // Torso top panel lines (horizontal)
    for (int i = 0; i < 3; i++) {
        float py = kTorsoTopY - kTorsoTopHeight * 0.5f + (i + 1) * (kTorsoTopHeight * 0.25f);
        const Mesh* panel = (i == 0) ? &torsoPanel4_ : (i == 1 ? &torsoPanel5_ : &torsoPanel6_);
        drawPart(*this, *panel, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.0f, py, kTorsoTopDepth * 0.5f + 0.02f)), body);
    }

    // Torso top side panels (vertical)
    drawPart(*this, torsoSidePanel1_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(-kTorsoTopWidth * 0.5f - 0.02f, kTorsoTopY, 0.0f)), body);
    drawPart(*this, torsoSidePanel1_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(kTorsoTopWidth * 0.5f + 0.02f, kTorsoTopY, 0.0f)), body);

    // Torso top horizontal panels
    drawPart(*this, torsoHPanel1_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(0.0f, kTorsoTopY - 0.08f, kTorsoTopDepth * 0.5f + 0.02f)), body);
    drawPart(*this, torsoHPanel1_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(0.0f, kTorsoTopY + 0.08f, kTorsoTopDepth * 0.5f + 0.02f)), body);

    // Torso vertical seam (center)
    drawPart(*this, torsoSeam_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(0.0f, kTorsoTopY, kTorsoTopDepth * 0.5f + 0.02f)), body);

    // Torso side panels (vertical on upper torso)
    drawPart(*this, torsoSidePanel1_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(-kTorsoTopWidth * 0.5f - 0.02f, kTorsoTopY, 0.0f)), body);
    drawPart(*this, torsoSidePanel1_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(kTorsoTopWidth * 0.5f + 0.02f, kTorsoTopY, 0.0f)), body);

    // Chest display panel
    drawPart(*this, chest_, accentMat,
             placed(Vector3{0.0f, kLegHeight + kTorsoBottomHeight + 0.3f, 0.4f + 0.03f}), body);
    drawPart(*this, chestDisplay_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(0.0f, kLegHeight + kTorsoBottomHeight + 0.3f, 0.4f + 0.06f)), body);

    const float headY = kLegHeight + 1.2f + 0.3f;  // == kRobotEyeHeight
    drawPart(*this, head_, bodyMat, placed(Vector3{0.0f, headY, 0.0f}), body);
    drawPart(*this, visor_, accentMat, placed(Vector3{0.0f, headY + 0.02f, 0.33f}), body);

    // Helmet vents
    drawPart(*this, helmetVentL_, ventMat,
             MatrixMultiply(partScale, MatrixTranslate(-0.28f, headY + 0.05f, 0.28f)), body);
    drawPart(*this, helmetVentR_, ventMat,
             MatrixMultiply(partScale, MatrixTranslate(0.28f, headY + 0.05f, 0.28f)), body);

    // Visor strips
    drawPart(*this, visorStrip1_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(-0.15f, headY, 0.33f)), body);
    drawPart(*this, visorStrip2_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(0.15f, headY, 0.33f)), body);
    drawPart(*this, visorStrip3_, detailMat,
             MatrixMultiply(partScale, MatrixTranslate(0.0f, headY, 0.33f)), body);

    // --- Shoulder pads + armor plates ---
    for (const int side : {-1, 1}) {
        const float sideF = side < 0 ? -1.0f : 1.0f;
        drawPart(*this, pad_, bodyMat,
                 placed(Vector3{sideF * kShoulderX, kShoulderY + 0.18f, kShoulderZ}),
                 body);

        // Shoulder armor plates
        drawPart(*this, (side < 0 ? shoulderPlateL_ : shoulderPlateR_), detailMat,
                 MatrixMultiply(partScale,
                                MatrixTranslate(sideF * (kShoulderX + 0.12f), kShoulderY + 0.10f, kShoulderZ - 0.02f)),
                 body);
    }

    // Backpack unit
    drawPart(*this, backpack_, bodyMat,
             MatrixMultiply(partScale, MatrixTranslate(0.0f, kTorsoTopY + 0.30f, -kTorsoTopDepth * 0.5f - 0.12f)), body);

    // --- Arms (body space): shoulder -> upper arm -> elbow -> lower arm -------
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        if (armDestroyed[left ? 0 : 1]) continue;
        const ArmPose arm = armPose(left);
        const float sideF = left ? -1.0f : 1.0f;

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        drawPart(*this, upperArm_, bodyMat, part(upperCenter, arm.upperPitch), body);

        // Shoulder cable
        drawPart(*this, cableUpperArm_, cableMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateZ(0.0f),
                                               MatrixTranslate(sideF * (kShoulderX + 0.05f),
                                                               kShoulderY - kUpperArmLen * 0.4f, kShoulderZ))),
                 body);

        // Elbow joint + pistons
        drawPart(*this, joint_, accentMat, part(arm.elbow, arm.lowerPitch), body);
        drawPart(*this, elbowJoint_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(arm.elbow.x, arm.elbow.y - 0.02f, arm.elbow.z)), body);
        drawPart(*this, elbowPiston1_, pistonMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                               MatrixTranslate(arm.elbow.x - sideF * 0.10f,
                                                               arm.elbow.y + 0.12f, arm.elbow.z))),
                 body);
        drawPart(*this, elbowPiston2_, pistonMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                               MatrixTranslate(arm.elbow.x + sideF * 0.10f,
                                                               arm.elbow.y + 0.12f, arm.elbow.z))),
                 body);

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        drawPart(*this, lowerArm_, bodyMat, part(lowerCenter, arm.lowerPitch), body);

        // Lower arm cable
        drawPart(*this, cableLowerArm_, cableMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateZ(0.0f),
                                               MatrixTranslate(sideF * (kShoulderX + 0.05f),
                                                               arm.wrist.y + 0.15f, arm.wrist.z))),
                 body);

        drawPart(*this, gunMount_, accentMat, part(arm.wrist, arm.lowerPitch), body);

        // Barrel + vents
        const Vector3 barrelCenter = Vector3Scale(Vector3Add(arm.wrist, arm.muzzle), 0.5f);
        drawPart(*this, barrel_, accentMat, part(barrelCenter, PI * 0.5f + arm.lowerPitch), body);
        drawPart(*this, barrelVent1_, ventMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                               MatrixTranslate(barrelCenter.x, barrelCenter.y, barrelCenter.z - 0.10f))),
                 body);
        drawPart(*this, barrelVent2_, ventMat,
                 MatrixMultiply(partScale,
                                MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                               MatrixTranslate(barrelCenter.x, barrelCenter.y, barrelCenter.z + 0.10f))),
                 body);
    }
}

void RobotRig::drawRobotPieces(const Matrix& body, const Matrix& pelvis) const {
    drawParts(body, pelvis, nullptr, 1.0f);
}

void RobotRig::draw() const {
    applyMaterialColors();
    if (!visible) return;

    const Matrix body = swaggerBodyMatrix(*this);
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

    const FpFrame frame = fpFrame(*this, camera);
    const Matrix rolledBasis = MatrixMultiply(MatrixRotateZ(frame.roll),
                                              basisRotation(frame.basis));

    auto toWorld = [&](const Vector3& local) {
        // Rigid viewmodel roll about the anchor (applied in view space), then
        // the camera basis — shared with viewMuzzleWorld.
        const Vector3 scaled = Vector3Scale(local, kFpScale);
        const Vector3 rolled = Vector3RotateByAxisAngle(scaled, Vector3{0.0f, 0.0f, 1.0f},
                                                        frame.roll);
        return Vector3Add(frame.anchorWorld, basisPoint(frame.basis, rolled));
    };

    auto drawFpPart = [&](const Mesh& mesh, const Material& material,
                          const Vector3& center, float rotationX, float rotationY) {
        const Vector3 worldCenter = toWorld(center);
        // raymath's MatrixMultiply(A, B) computes B*A; build Basis*roll*Ry*Rx.
        const Matrix rotLocal =
            MatrixMultiply(MatrixRotateX(rotationX), MatrixRotateY(rotationY));
        const Matrix rotWorld = MatrixMultiply(rotLocal, rolledBasis);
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

Vector3 RobotRig::footWorld(bool left) const {
    const LegPose leg = legPose(left);
    return localToWorldPelvis(
        Vector3{leg.footCenter.x, leg.footCenter.y + kFootHeight * 0.5f, leg.footCenter.z});
}

Vector3 RobotRig::armBurstPoint(bool left) const {
    const ArmPose arm = armPose(left);
    return localToWorld(Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f));
}

Vector3 RobotRig::viewMuzzleWorld(bool left, const Camera3D& camera) const {
    // Same swagger frame as drawFirstPerson so bolts leave the drawn barrels.
    const FpFrame frame = fpFrame(*this, camera);
    const Vector3 scaled = Vector3Scale(fpArmPose(left).muzzle, kFpScale);
    const Vector3 rolled = Vector3RotateByAxisAngle(scaled, Vector3{0.0f, 0.0f, 1.0f},
                                                    frame.roll);
    return Vector3Add(frame.anchorWorld, basisPoint(frame.basis, rolled));
}

Vector3 RobotRig::fpAnchorLocal() const {
    // The body sways under the steady camera, so its offset mirrors into view
    // space (body-local +X shows up on the mirrored viewmodel x axis) and the
    // bob dips the drawn arms with the body.
    return Vector3{-swaggerSway * kFpSwaggerSway,
                   -kFpShoulderDrop + swaggerBob * kFpSwaggerBob,
                   kFpForwardOffset};
}

float RobotRig::fpViewRoll() const { return -swaggerRoll * kFpSwaggerRoll; }

float RobotRig::rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const {
    float best = maxDist;
    bool hit = false;
    RobotPart hitPart = RobotPart::None;

    auto testObb = [&](const Vector3& centerLocal, const Vector3& half, float pitch,
                       RobotPart part, bool pelvisSpace, float roll = 0.0f) {
        const Vector3 centerWorld =
            pelvisSpace ? localToWorldPelvis(centerLocal) : localToWorld(centerLocal);
        const float spaceYaw = pelvisSpace ? pelvisYaw : yaw;
        const float t = geom::rayObb(ray.position, ray.direction, centerWorld, half, spaceYaw,
                                     pitch, best, roll);
        if (t >= 0.0f && t < best) {
            best = t;
            hit = true;
            hitPart = part;
        }
    };

    // Torso halves (one shared Torso section) and head. The lower half is in
    // pelvis space so it tracks the pelvis twist; the upper half carries the
    // walk-swagger roll (its center comes from localToWorld, which also bakes
    // in the sway/bob offset).
    testObb(Vector3{0.0f, kTorsoTopY, 0.0f},
            Vector3{kTorsoTopWidth * 0.5f, kTorsoTopHeight * 0.5f, kTorsoTopDepth * 0.5f}, 0.0f,
            RobotPart::Torso, false, swaggerRoll);
    testObb(Vector3{0.0f, kTorsoBottomY, 0.0f},
            Vector3{kTorsoWidth * 0.5f, kTorsoBottomHeight * 0.5f, kTorsoDepth * 0.5f}, 0.0f,
            RobotPart::Torso, true);
    testObb(Vector3{0.0f, kLegHeight + 1.2f + 0.3f, 0.0f},
            Vector3{0.275f, 0.275f, 0.275f}, 0.0f, RobotPart::Head, false, swaggerRoll);

    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const RobotPart legPart = left ? RobotPart::LegL : RobotPart::LegR;

        // Thigh / shin / foot (pelvis space). The abduct term keeps the boxes
        // aligned with the side-step splay.
        const LegPose leg = legPose(left);
        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        testObb(thighCenter,
                Vector3{kThighWidth * 0.5f, kThighLen * 0.5f, kThighWidth * 0.5f},
                leg.thighPitch, legPart, true, leg.abduct);
        testObb(shinCenter,
                Vector3{kShinWidth * 0.5f, kShinLen * 0.5f, kShinWidth * 0.5f},
                leg.shinPitch, legPart, true, leg.abduct);
        testObb(leg.footCenter,
                Vector3{kFootWidth * 0.5f, kFootHeight * 0.5f, kFootLength * 0.5f},
                leg.footPitch, legPart, true, leg.abduct);

        // Upper arm / lower arm / weapon mount (body space). Destroyed arms
        // shattered away: they no longer block beams. They share the body
        // swagger roll.
        if (armDestroyed[left ? 0 : 1]) continue;
        const RobotPart armPart = left ? RobotPart::ArmL : RobotPart::ArmR;
        const ArmPose arm = armPose(left);
        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        testObb(upperCenter,
                Vector3{kUpperArmWidth * 0.5f, kUpperArmWidth * 0.5f, kUpperArmLen * 0.5f},
                arm.upperPitch, armPart, false, swaggerRoll);
        testObb(lowerCenter,
                Vector3{kLowerArmWidth * 0.5f, kLowerArmWidth * 0.5f, kLowerArmLen * 0.5f},
                arm.lowerPitch, armPart, false, swaggerRoll);
        testObb(arm.wrist, Vector3{0.16f, 0.13f, 0.13f}, arm.lowerPitch, armPart, false,
                swaggerRoll);
    }

    if (hit && partOut != nullptr) *partOut = hitPart;
    return hit ? best : -1.0f;
}
