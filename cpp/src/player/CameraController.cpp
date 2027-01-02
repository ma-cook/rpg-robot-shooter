#include "player/CameraController.hpp"

#include "ai/AIRobot.hpp"
#include "core/Input.hpp"
#include "math/Geom.hpp"
#include "player/PlayerRobot.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"

CameraController::CameraController(Camera3D& camera, PlayerRobot& player,
                                   const InputManager& input, const Arena& arena,
                                   const std::vector<AIRobot*>* targets,
                                   const std::vector<Building>* buildings)
    : camera_(camera), player_(player), input_(input), arena_(arena), targets_(targets),
      buildings_(buildings) {
    yaw = player.yaw;
}

void CameraController::setSpectatorTarget(const AIRobot* target) {
    spectatorTarget_ = target;
    if (target != nullptr) {
        firstPerson = false;
        yaw = target->yaw;
        pitch = 0.0f;
    }
}

void CameraController::update(float dt) {
    updateLook(dt);
    syncTransformAndAim();
}

void CameraController::updateLook(float /*dt*/) {
    const Vector2 delta = input_.consumeMouseDelta();
    if (delta.x != 0.0f || delta.y != 0.0f) {
        yaw -= delta.x * kLookSensitivity;
        pitch -= delta.y * kLookSensitivity;
        pitch = std::max(-kMaxPitch, std::min(kMaxPitch, pitch));

        if (yaw > PI) yaw -= PI * 2.0f;
        else if (yaw < -PI) yaw += PI * 2.0f;
    }

    if (spectatorTarget_ != nullptr) {
        firstPerson = false;
    } else if (input_.viewToggled()) {
        firstPerson = !firstPerson;
    }
}

void CameraController::syncTransformAndAim() {
    // The world rig is always visible: in first person the camera sits at the
    // robot's current-frame eye anchor and hides the head assembly so the
    // player sees their own shoulders, arms and torso top without ever seeing
    // the back or inside of their own head.
    player_.rig.visible = true;

    const RobotRig& focusRig =
        spectatorTarget_ != nullptr ? spectatorTarget_->rig : player_.rig;
    // Eye fixed to the swaying body frame: the upper-body roll/sway/bob ride
    // exactly like the drawn rig, and crouch/jump/dash dips come via
    // visualYOffset inside eyeWorld - the camera is locked to the robot's
    // current-frame motion in every state.
    const Vector3 eyePosition = focusRig.eyeWorld();

    if (firstPerson && spectatorTarget_ == nullptr) {
        camera_.position = eyePosition;
        const float cosPitch = std::cos(pitch);
        camera_.target = Vector3Add(eyePosition, Vector3{std::sin(yaw) * cosPitch,
                                                         std::sin(pitch),
                                                         std::cos(yaw) * cosPitch});
        // Roll the view with the body's walk swagger: rotate world-up about
        // the horizontal body-forward axis, matching the rig's upper-body
        // roll (about its local Z).
        const Vector3 rollAxis{std::sin(yaw), 0.0f, std::cos(yaw)};
        camera_.up = Vector3RotateByAxisAngle(Vector3{0.0f, 1.0f, 0.0f}, rollAxis,
                                              focusRig.swaggerRoll);
        // Hide the entire head/face assembly in first person so neither the
        // visor nor the skull/neck can ever occlude the camera view.
        player_.rig.hideFace = true;
    } else {
        camera_.up = Vector3{0.0f, 1.0f, 0.0f};
        player_.rig.hideFace = false;
        // Orbit the eye point along the full yaw+pitch look direction and look
        // along that same direction, so the crosshair (screen center) tracks
        // the mouse exactly like first person and aiming works at any
        // elevation. The boom height drops the robot below the crosshair.
        const float cosPitch = std::cos(pitch);
        const Vector3 forward{std::sin(yaw) * cosPitch, std::sin(pitch),
                              std::cos(yaw) * cosPitch};
        const float rigScale =
            std::max(1.0f, focusRig.build().topHeight / 6.84f);
        camera_.position = Vector3Add(
            eyePosition, Vector3Scale(forward, -kThirdPersonDistance * rigScale));
        camera_.position.y += kThirdPersonHeight * rigScale;
        const float floorY = arena_.basementGroundHeight(
            camera_.position, focusRig.position.y, 2.0f, nullptr);
        camera_.position.y = std::max(camera_.position.y, floorY + 0.35f);
        if (arena_.basement().enabled &&
            focusRig.position.y < arena_.basement().ceilingY + 0.25f &&
            !arena_.inBasementRampOpening(camera_.position.x, camera_.position.z, 0.5f)) {
            camera_.position.y =
                std::min(camera_.position.y, arena_.basement().ceilingY - 0.45f);
        }
        camera_.target = Vector3Add(camera_.position, forward);
    }

    updateAim();
}

void CameraController::updateAim() {
    const Vector3 cameraDir = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));

    // Walk swagger sways the aim ray, not the camera view: rotate the ray by
    // the rig's aim-sway yaw/pitch in camera space (yaw about the camera up,
    // then pitch about the camera right). The reticle offset is the exact
    // perspective projection of that rotation, so the crosshair sits on the
    // ray the shots follow. Aiming (or spectating) settles the sway to zero.
    Vector3 rayDir = cameraDir;
    aimSwayPixels = Vector2{0.0f, 0.0f};
    if (spectatorTarget_ == nullptr &&
        (player_.rig.swaggerAimYaw != 0.0f || player_.rig.swaggerAimPitch != 0.0f)) {
        Vector3 forward = cameraDir;
        Vector3 right = Vector3CrossProduct(forward, camera_.up);
        if (Vector3Length(right) < 1e-6f) right = Vector3{1.0f, 0.0f, 0.0f};
        right = Vector3Normalize(right);
        const Vector3 up = Vector3Normalize(Vector3CrossProduct(right, forward));

        rayDir = Vector3RotateByAxisAngle(forward, up, player_.rig.swaggerAimYaw);
        rayDir = Vector3RotateByAxisAngle(rayDir, right, player_.rig.swaggerAimPitch);
        rayDir = Vector3Normalize(rayDir);

        const float zc = Vector3DotProduct(rayDir, forward);
        if (zc > 1e-4f) {
            const float tanHalfY = std::tan(camera_.fovy * DEG2RAD * 0.5f);
            const float tanHalfX =
                tanHalfY * static_cast<float>(GetScreenWidth()) /
                static_cast<float>(GetScreenHeight());
            aimSwayPixels.x = Vector3DotProduct(rayDir, right) / zc / tanHalfX *
                              static_cast<float>(GetScreenWidth()) * 0.5f;
            aimSwayPixels.y = -Vector3DotProduct(rayDir, up) / zc / tanHalfY *
                              static_cast<float>(GetScreenHeight()) * 0.5f;
        }
    }

    const Ray ray{camera_.position, rayDir};

    // Cap aim raycasts at 400u (> max rifle range 350u and > fog end 300u),
    // cutting city grid DDA traversal by 60% every frame.
    constexpr float kMaxAimDist = 400.0f;
    float bestT = -1.0f;
    hitEnemy = false;
    hitAlly = false;
    hitRobot_ = nullptr;

    for (const BoundingBox& box : arena_.obstacles()) {
        const float t = geom::rayAabb(ray.position, ray.direction, box, kMaxAimDist);
        if (t >= 0.0f && (bestT < 0.0f || t < bestT)) {
            bestT = t;
            hitRobot_ = nullptr;
        }
    }
    for (BuildingPiece* piece :
         arena_.rayCandidates(ray.position, ray.direction, bestT < 0.0f ? kMaxAimDist : bestT)) {
        if (piece == nullptr || piece->health <= 0.0f) continue;
        // Use the piece's own hit test so hollow frames preserve their openings.
        const float t = piece->rayHit(ray, bestT < 0.0f ? kMaxAimDist : bestT, nullptr);
        if (t >= 0.0f && (bestT < 0.0f || t < bestT)) {
            bestT = t;
            hitRobot_ = nullptr;
        }
    }
    {
        float basementT = 0.0f;
        if (arena_.rayHitBasement(ray, bestT < 0.0f ? kMaxAimDist : bestT, basementT) &&
            (bestT < 0.0f || basementT < bestT)) {
            bestT = basementT;
            hitRobot_ = nullptr;
        }
    }
    if (targets_) {
        const float maxRobotDist = bestT < 0.0f ? kMaxAimDist : bestT;
        for (const AIRobot* target : *targets_) {
            if (target == nullptr || target->health <= 0.0f) continue;
            // Cheap bounding-sphere reject before testing ~10 robot OBBs.
            const float halfH = target->build().topHeight * 0.5f;
            const Vector3 center{target->position.x, target->position.y + halfH,
                                 target->position.z};
            const Vector3 toCenter = Vector3Subtract(center, ray.position);
            const float proj = Vector3DotProduct(toCenter, ray.direction);
            const float boundR = halfH + target->build().radius + 1.0f;
            if (proj < -boundR || proj > maxRobotDist + boundR) continue;
            const float perpSq = Vector3LengthSqr(toCenter) - proj * proj;
            if (perpSq > boundR * boundR) continue;

            const float t =
                target->rig.rayHit(ray, bestT < 0.0f ? kMaxAimDist : bestT);
            if (t >= 0.0f && (bestT < 0.0f || t < bestT)) {
                bestT = t;
                hitRobot_ = target;
            }
        }
    }

    if (hitRobot_ != nullptr) {
        hitEnemy = hitRobot_->teamId != player_.teamId;
        hitAlly = !hitEnemy;
    }

    if (bestT >= 0.0f) {
        aimPoint = Vector3Add(ray.position, Vector3Scale(ray.direction, bestT));
    } else {
        aimPoint = Vector3Add(camera_.position, Vector3Scale(rayDir, 60.0f));
    }
    aimDirection = rayDir;
}
