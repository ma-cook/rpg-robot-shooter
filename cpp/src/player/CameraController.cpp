#include "player/CameraController.hpp"

#include "ai/AIRobot.hpp"
#include "core/Input.hpp"
#include "math/Geom.hpp"
#include "player/PlayerRobot.hpp"
#include "world/Arena.hpp"

CameraController::CameraController(Camera3D& camera, PlayerRobot& player,
                                   const InputManager& input, const Arena& arena,
                                   const AIRobot* target)
    : camera_(camera), player_(player), input_(input), arena_(arena), target_(target) {
    yaw = player.yaw;
}

void CameraController::update(float /*dt*/) {
    // 1. Integrate pointer-lock mouse deltas into the look angles.
    const Vector2 delta = input_.consumeMouseDelta();
    if (delta.x != 0.0f || delta.y != 0.0f) {
        // Moving the mouse right (dx > 0) turns right: yaw decreases because
        // yaw = atan2(dx, dz) grows counter-clockwise when seen from above.
        yaw -= delta.x * kLookSensitivity;
        // Moving the mouse up (dy < 0) looks up: pitch increases.
        pitch -= delta.y * kLookSensitivity;
        pitch = std::max(-kMaxPitch, std::min(kMaxPitch, pitch));

        // Wrap yaw into [-PI, PI] to keep it stable over long sessions.
        if (yaw > PI) yaw -= PI * 2.0f;
        else if (yaw < -PI) yaw += PI * 2.0f;
    }

    // KeyV toggles first/third person.
    if (IsKeyPressed(KEY_V)) firstPerson = !firstPerson;

    // 2. Place the camera.
    // First person sits inside the rig's head, so the robot's own boxes
    // (visor, chest plate, arms) would fill the view like a wall — hide the
    // body while the camera is in the head. Lasers still hit the player
    // because the rig's hit boxes do not care about visibility.
    player_.rig.visible = !firstPerson;

    const Vector3 eyePosition = Vector3Add(player_.position, Vector3{0.0f, kRobotEyeHeight, 0.0f});

    if (firstPerson) {
        camera_.position = eyePosition;
        // Look along the FRESH yaw/pitch (never a stale aimDirection).
        const float cosPitch = std::cos(pitch);
        camera_.target = Vector3Add(eyePosition, Vector3{std::sin(yaw) * cosPitch,
                                                         std::sin(pitch),
                                                         std::cos(yaw) * cosPitch});
    } else {
        // Orbit behind and above the robot, looking at its head.
        const Vector3 back{-std::sin(yaw) * std::cos(pitch), 0.0f,
                           -std::cos(yaw) * std::cos(pitch)};
        camera_.position = Vector3Add(eyePosition, Vector3Scale(back, kThirdPersonDistance));
        camera_.position.y = eyePosition.y + kThirdPersonHeight;
        camera_.target = Vector3Add(player_.position, Vector3{0.0f, kThirdPersonLookHeight, 0.0f});
    }

    // 3. Raycast from the camera through the screen center to find the aim
    //    point. In third person this ray starts at the orbiting camera, so
    //    the lasers still converge on whatever is under the crosshair.
    updateAim();
}

void CameraController::updateAim() {
    // Fallback direction from the look angles, used when the ray hits nothing.
    const float cosPitch = std::cos(pitch);
    aimDirection = Vector3Normalize(Vector3{std::sin(yaw) * cosPitch, std::sin(pitch),
                                            std::cos(yaw) * cosPitch});

    // The center-screen ray runs along the camera's forward axis.
    const Vector3 cameraDir = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
    const Ray ray{camera_.position, cameraDir};

    // Closest hit among the level obstacles and the AI robot's hit boxes.
    // (The JS version also raycast the player's own rig and skipped those
    // hits; the port never tests the player rig, so no filter is needed.)
    float bestT = -1.0f;
    bool hitEnemy = false;
    for (const BoundingBox& box : arena_.obstacles()) {
        const float t = geom::rayAabb(ray.position, ray.direction, box, 1000.0f);
        if (t >= 0.0f && (bestT < 0.0f || t < bestT)) {
            bestT = t;
            hitEnemy = false;
        }
    }
    if (target_) {
        const float t = target_->rig.rayHit(ray, bestT < 0.0f ? 1000.0f : bestT);
        if (t >= 0.0f && (bestT < 0.0f || t < bestT)) {
            bestT = t;
            hitEnemy = true;
        }
    }

    if (bestT >= 0.0f) {
        aimPoint = Vector3Add(ray.position, Vector3Scale(ray.direction, bestT));
        aimDirection = cameraDir;
        hitEnemy = hitEnemy;
    } else {
        // Nothing in reach: aim 60 units out along the look direction.
        aimPoint = Vector3Add(camera_.position, Vector3Scale(aimDirection, 60.0f));
        hitEnemy = false;
    }
}
