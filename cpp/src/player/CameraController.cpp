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

void CameraController::update(float /*dt*/) {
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
    } else if (IsKeyPressed(KEY_V)) {
        firstPerson = !firstPerson;
    }

    if (spectatorTarget_ != nullptr) {
        player_.rig.visible = true;
    } else {
        player_.rig.visible = !firstPerson;
    }

    const Vector3 focusPosition =
        spectatorTarget_ != nullptr ? spectatorTarget_->position : player_.position;
    const Vector3 eyePosition =
        Vector3Add(focusPosition, Vector3{0.0f, kRobotEyeHeight, 0.0f});

    if (firstPerson && spectatorTarget_ == nullptr) {
        camera_.position = eyePosition;
        const float cosPitch = std::cos(pitch);
        camera_.target = Vector3Add(eyePosition, Vector3{std::sin(yaw) * cosPitch,
                                                         std::sin(pitch),
                                                         std::cos(yaw) * cosPitch});
    } else {
        const Vector3 back{-std::sin(yaw) * std::cos(pitch), 0.0f,
                           -std::cos(yaw) * std::cos(pitch)};
        camera_.position = Vector3Add(eyePosition, Vector3Scale(back, kThirdPersonDistance));
        camera_.position.y = eyePosition.y + kThirdPersonHeight;
        camera_.target = Vector3Add(focusPosition, Vector3{0.0f, kThirdPersonLookHeight, 0.0f});
    }

    updateAim();
}

void CameraController::updateAim() {
    const Vector3 cameraDir = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
    const Ray ray{camera_.position, cameraDir};

    float bestT = -1.0f;
    hitEnemy = false;
    hitAlly = false;
    hitRobot_ = nullptr;

    for (const BoundingBox& box : arena_.obstacles()) {
        const float t = geom::rayAabb(ray.position, ray.direction, box, 1000.0f);
        if (t >= 0.0f && (bestT < 0.0f || t < bestT)) {
            bestT = t;
            hitRobot_ = nullptr;
        }
    }
    if (buildings_) {
        for (const Building& building : *buildings_) {
            for (const auto& piece : building.pieces) {
                if (!piece || piece->health <= 0.0f) continue;
                const float t =
                    geom::rayObb(ray.position, ray.direction, piece->center, piece->half,
                                 piece->yaw, 0.0f, bestT < 0.0f ? 1000.0f : bestT);
                if (t >= 0.0f && (bestT < 0.0f || t < bestT)) {
                    bestT = t;
                    hitRobot_ = nullptr;
                }
            }
        }
    }
    if (targets_) {
        for (const AIRobot* target : *targets_) {
            if (target == nullptr || target->health <= 0.0f) continue;
            const float t =
                target->rig.rayHit(ray, bestT < 0.0f ? 1000.0f : bestT);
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
        aimPoint = Vector3Add(camera_.position, Vector3Scale(cameraDir, 60.0f));
    }
    aimDirection = cameraDir;
}
