#include "world/CollapseSystem.hpp"

#include "core/DamageSystem.hpp"
#include "robot/RobotFactory.hpp"
#include "world/Highway.hpp"

#include <algorithm>

CollapseSystem::CollapseSystem(std::vector<Building>* buildings, DamageSystem& damageSystem)
    : buildings_(buildings), damageSystem_(damageSystem) {
    damageSystem_.addDeathListener([this](Damageable& entity) { onPieceDeath(entity); });
}

bool CollapseSystem::containsPiece(const Building& building, const BuildingPiece* piece) {
    for (const auto& candidate : building.pieces) {
        if (candidate.get() == piece) return true;
    }
    return false;
}

void CollapseSystem::onPieceDeath(Damageable& entity) {
    auto* piece = dynamic_cast<BuildingPiece*>(&entity);
    if (piece == nullptr) return;

    Building* owner = nullptr;
    if (buildings_ != nullptr) {
        for (Building& building : *buildings_) {
            if (containsPiece(building, piece)) {
                owner = &building;
                break;
            }
        }
    }
    if (owner == nullptr && highway_ != nullptr &&
        containsPiece(highway_->building, piece)) {
        owner = &highway_->building;
    }
    if (owner == nullptr) return;

    // A missing facade piece invalidates the far silhouette box so the gap
    // (or collapse) renders with real, full-detail geometry.
    owner->markPieceLost(*piece);

    // Pillars are shared full-height pieces: their loss stresses every floor.
    if (piece->type == PieceType::Pillar) {
        for (int floor = 0; floor < owner->floors; ++floor) {
            evaluateFloor(*owner, floor);
        }
    } else if (piece->floorIndex >= 0) {
        evaluateFloor(*owner, piece->floorIndex);
    }
}

void CollapseSystem::evaluateFloor(Building& building, int floor) {
    if (floor < 0 || floor >= static_cast<int>(building.collapsedFloors.size())) return;
    const size_t index = static_cast<size_t>(floor);
    if (building.collapsedFloors[index] != 0) return;
    if (building.structuralRatio(floor) <= kCollapseRatio) return;
    building.collapsedFloors[index] = 1;
    building.triggerCollapse(floor);
}

float CollapseSystem::fallDamage(const BuildingPiece& piece) const {
    const float raw = kFallDamageMin +
                      kFallDamageScale * (piece.half.x + piece.half.y + piece.half.z);
    return std::clamp(raw, kFallDamageMin, kFallDamageMax);
}

void CollapseSystem::damageRobotsUnder(BuildingPiece& piece,
                                       const std::vector<RobotTarget>& robots) {
    if (piece.hasHitRobot) return;
    // Conservative test: the piece's bounding sphere against the robot capsule
    // (kRobotRadius on x/z, 0..kRobotTopHeight on y).
    const float boundRadius = Vector3Length(piece.half);
    const float reach = boundRadius + kRobotRadius;
    for (const RobotTarget& robot : robots) {
        if (robot.entity == nullptr || robot.position == nullptr) continue;
        const float dx = piece.center.x - robot.position->x;
        const float dz = piece.center.z - robot.position->z;
        if (dx * dx + dz * dz > reach * reach) continue;
        const float bottom = piece.center.y - boundRadius;
        const float top = piece.center.y + boundRadius;
        if (bottom > kRobotTopHeight || top < 0.0f) continue;

        piece.hasHitRobot = true;
        damageSystem_.applyDamage(*robot.entity, fallDamage(piece), piece.center,
                                  RobotPart::None);
        return;
    }
}

void CollapseSystem::crumbleIfSteppedOn(BuildingPiece& piece,
                                        const std::vector<RobotTarget>& robots) {
    const float reach = std::max(piece.half.x, piece.half.z) + kRobotRadius;
    for (const RobotTarget& robot : robots) {
        if (robot.entity == nullptr || robot.position == nullptr) continue;
        const float dx = piece.center.x - robot.position->x;
        const float dz = piece.center.z - robot.position->z;
        if (dx * dx + dz * dz > reach * reach) continue;
        // Kill through the DamageSystem so the death listeners spawn debris.
        damageSystem_.applyDamage(piece, 1.0e6f, piece.center, RobotPart::None);
        return;
    }
}

void CollapseSystem::update(float dt, const std::vector<RobotTarget>& robots) {
    if (dt <= 0.0f) return;
    if (buildings_ != nullptr) {
        for (Building& building : *buildings_) updateStructure(building, dt, robots);
    }
    if (highway_ != nullptr) updateStructure(highway_->building, dt, robots);
}

void CollapseSystem::updateStructure(Building& building, float dt,
                                     const std::vector<RobotTarget>& robots) {
    {
        for (auto& piece : building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            if (piece->state == PieceState::Standing) continue;

            if (piece->state == PieceState::Falling) {
                if (piece->fallDelay > 0.0f) {
                    piece->fallDelay -= dt;
                } else {
                    piece->velocity.y -= kGravity * dt;
                    piece->center = Vector3Add(piece->center,
                                               Vector3Scale(piece->velocity, dt));
                    piece->fallPitch += piece->spin.x * dt;
                    piece->fallRoll += piece->spin.z * dt;

                    // Settle flat on the ground: rest on the thinnest half-extent.
                    const float restY =
                        std::min(std::min(piece->half.x, piece->half.y), piece->half.z) +
                        kRestMargin;
                    if (piece->center.y <= restY) {
                        piece->center.y = restY;
                        piece->velocity = Vector3{};
                        piece->spin = Vector3{};
                        piece->state = PieceState::Fallen;
                    } else {
                        damageRobotsUnder(*piece, robots);
                    }

                    if (piece->center.y < kKillY) {
                        piece->health = 0.0f;  // failsafe: fell out of the world
                        building.markPieceLost(*piece);
                        continue;
                    }
                }
            }

            if (piece->state == PieceState::Fallen) {
                crumbleIfSteppedOn(*piece, robots);
            }
        }
    }
}
