#include "world/CollapseSystem.hpp"

#include "core/DamageSystem.hpp"
#include "robot/RobotFactory.hpp"
#include "world/Arena.hpp"
#include "world/Highway.hpp"

#include <algorithm>

namespace {
/** How often the active-piece list is re-synced with the full piece set. */
constexpr float kActiveRescanInterval = 0.5f;
}  // namespace

CollapseSystem::CollapseSystem(std::vector<Building>* buildings, DamageSystem& damageSystem)
    : buildings_(buildings), damageSystem_(damageSystem) {
    damageSystem_.addDeathListener([this](Damageable& entity) { onPieceDeath(entity); });
}

void CollapseSystem::setHighway(Highway* highway) {
    highway_ = highway;
    ownerMapDirty_ = true;
}

void CollapseSystem::rebuildOwnerMap() {
    ownerOfPiece_.clear();
    if (buildings_ != nullptr) {
        for (size_t b = 0; b < buildings_->size(); ++b) {
            for (const auto& piece : (*buildings_)[b].pieces) {
                if (piece) ownerOfPiece_.emplace(piece.get(), static_cast<int>(b));
            }
        }
    }
    if (highway_ != nullptr) {
        for (const auto& piece : highway_->building.pieces) {
            if (piece) ownerOfPiece_.emplace(piece.get(), -1);
        }
    }
}

Building* CollapseSystem::findOwner(const BuildingPiece* piece) {
    if (ownerMapDirty_) {
        rebuildOwnerMap();
        ownerMapDirty_ = false;
    }
    const auto it = ownerOfPiece_.find(piece);
    if (it != ownerOfPiece_.end()) {
        if (it->second < 0) return highway_ != nullptr ? &highway_->building : nullptr;
        return &(*buildings_)[static_cast<size_t>(it->second)];
    }
    // Fallback for pieces created after the map was built (e.g. test
    // fixtures that append buildings later): scan, then cache the hit.
    if (buildings_ != nullptr) {
        for (size_t b = 0; b < buildings_->size(); ++b) {
            for (const auto& candidate : (*buildings_)[b].pieces) {
                if (candidate.get() == piece) {
                    ownerOfPiece_.emplace(piece, static_cast<int>(b));
                    return &(*buildings_)[b];
                }
            }
        }
    }
    if (highway_ != nullptr) {
        for (const auto& candidate : highway_->building.pieces) {
            if (candidate.get() == piece) {
                ownerOfPiece_.emplace(piece, -1);
                return &highway_->building;
            }
        }
    }
    return nullptr;
}

void CollapseSystem::onPieceDeath(Damageable& entity) {
    auto* piece = dynamic_cast<BuildingPiece*>(&entity);
    if (piece == nullptr) return;
    if (arena_ != nullptr) arena_->markRayPieceDead(*piece);
    if (piece->affectsNavigation) damageSystem_.notifyNavigationChanged();

    Building* owner = findOwner(piece);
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

    // Also catch buildings destroyed across multiple floors without hitting
    // the single-floor trigger yet (e.g., upper-floor destruction).
    if (!owner->scrapSpawned && owner->floors > 0 &&
        (highway_ == nullptr || owner != &highway_->building)) {
        int totalStruct = 0;
        int deadStruct = 0;
        for (const auto& p : owner->pieces) {
            if (!p) continue;
            if (p->type == PieceType::Pillar || p->type == PieceType::WallPanel ||
                p->type == PieceType::WindowFrame || p->type == PieceType::WindowGlass) {
                ++totalStruct;
                if (p->health <= 0.0f || p->state != PieceState::Standing) ++deadStruct;
            }
        }
        if (totalStruct > 0 &&
            static_cast<float>(deadStruct) / static_cast<float>(totalStruct) > 0.45f) {
            owner->scrapSpawned = true;
            if (onBuildingDestroyed_) onBuildingDestroyed_(*owner);
        }
    }
}

void CollapseSystem::evaluateFloor(Building& building, int floor) {
    if (floor < 0 || floor >= static_cast<int>(building.collapsedFloors.size())) return;
    const size_t index = static_cast<size_t>(floor);
    if (building.collapsedFloors[index] != 0) return;
    if (building.structuralRatio(floor) <= kCollapseRatio) return;
    building.collapsedFloors[index] = 1;
    damageSystem_.notifyNavigationChanged();
    building.triggerCollapse(floor);
    if (onFloorCollapsed_) onFloorCollapsed_(building, floor);
    if (highway_ == nullptr || &building != &highway_->building) {
        building.schedulePillarCollapse(floor, kPillarCollapseDelay);
    }
    activeDirty_ = true;  // newly falling pieces & delayed pillars must join the work list

    // Ground-floor collapse (or collapse of a low-rise building) destroys the
    // building and flings out its 1 ton of salvageable scrap metal once.
    if (!building.scrapSpawned &&
        (highway_ == nullptr || &building != &highway_->building) &&
        (floor == 0 || building.floors <= 2)) {
        building.scrapSpawned = true;
        if (onBuildingDestroyed_) onBuildingDestroyed_(building);
    }
}

bool CollapseSystem::collapseBuildingForPiece(const BuildingPiece* piece) {
    if (piece == nullptr) return false;
    Building* owner = findOwner(piece);
    if (owner == nullptr) return false;
    if (highway_ != nullptr && owner == &highway_->building) return false;
    if (owner->floors <= 0 || owner->collapsedFloors.empty()) return false;

    const bool newlyCollapsed = (owner->collapsedFloors[0] == 0);
    if (newlyCollapsed) {
        for (auto& flag : owner->collapsedFloors) flag = 1;
        damageSystem_.notifyNavigationChanged();
        owner->triggerCollapse(0);
        if (onFloorCollapsed_) onFloorCollapsed_(*owner, 0);
        // Single-story structures have no floorIndex > 0 above ground: drop
        // their standing walls/windows directly so they collapse immediately too.
        if (owner->floors == 1) {
            for (auto& p : owner->pieces) {
                if (!p || p->health <= 0.0f || p->state != PieceState::Standing) continue;
                if (p->floorIndex == 0 &&
                    (p->type == PieceType::WallPanel || p->type == PieceType::WindowFrame ||
                     p->type == PieceType::WindowGlass || p->type == PieceType::DoorFrame)) {
                    p->state = PieceState::Falling;
                    p->fallDelay = 0.0f;
                    p->velocity = Vector3{0.0f, -1.5f, 0.0f};
                    p->spin = Vector3{0.8f, 0.0f, 0.6f};
                }
            }
        }
        owner->schedulePillarCollapse(0, kPillarCollapseDelay);
        activeDirty_ = true;

        if (!owner->scrapSpawned) {
            owner->scrapSpawned = true;
            if (onBuildingDestroyed_) onBuildingDestroyed_(*owner);
        }
    }
    return true;
}

float CollapseSystem::fallDamage(const BuildingPiece& piece) const {
    const float raw = kFallDamageMin +
                      kFallDamageScale * (piece.half.x + piece.half.y + piece.half.z);
    return std::clamp(raw, kFallDamageMin, kFallDamageMax);
}

void CollapseSystem::damageRobotsUnder(BuildingPiece& piece,
                                       const std::vector<RobotTarget>& robots) {
    if (piece.hasHitRobot) return;
    const Building* owner = findOwner(&piece);
    float buildingHeight = piece.center.y + piece.half.y;
    if (owner != nullptr) {
        const float boundsH = owner->boundsMax.y - owner->boundsMin.y;
        const float floorsH = static_cast<float>(owner->floors) * owner->floorHeight;
        buildingHeight = std::max(boundsH, floorsH);
    }

    const float boundRadius = Vector3Length(piece.half);
    for (const RobotTarget& robot : robots) {
        if (robot.entity == nullptr || robot.position == nullptr) continue;
        // Large Titans shrug off collapses from buildings shorter than themselves;
        // only buildings taller than the Large robot deal collapse damage to it.
        if (robot.isLarge && owner != nullptr && buildingHeight <= robot.height) {
            continue;
        }
        const float reach = boundRadius + robot.radius;
        const float dx = piece.center.x - robot.position->x;
        const float dz = piece.center.z - robot.position->z;
        if (dx * dx + dz * dz > reach * reach) continue;
        const float bottom = piece.center.y - boundRadius;
        const float top = piece.center.y + boundRadius;
        if (bottom > robot.position->y + robot.height || top < robot.position->y) continue;

        piece.hasHitRobot = true;
        float dmg = fallDamage(piece);
        if (robot.isTitan) {
            dmg *= kTitanFallDamageMultiplier;
        }
        damageSystem_.applyDamage(*robot.entity, dmg, piece.center,
                                  RobotPart::None, /*isWeaponFire=*/false);
        return;
    }
}

void CollapseSystem::crumbleIfSteppedOn(BuildingPiece& piece,
                                        const std::vector<RobotTarget>& robots) {
    for (const RobotTarget& robot : robots) {
        if (robot.entity == nullptr || robot.position == nullptr) continue;
        const float reach = std::max(piece.half.x, piece.half.z) + robot.radius;
        const float dx = piece.center.x - robot.position->x;
        const float dz = piece.center.z - robot.position->z;
        if (dx * dx + dz * dz > reach * reach) continue;
        // Kill through the DamageSystem so the death listeners spawn debris.
        damageSystem_.applyDamage(piece, 1.0e6f, piece.center, RobotPart::None);
        return;
    }
}

void CollapseSystem::rebuildActivePieces() {
    activePieces_.clear();
    const auto collect = [this](Building& building) {
        for (auto& piece : building.pieces) {
            if (piece && piece->health > 0.0f &&
                (piece->state != PieceState::Standing || piece->pillarCollapsePending)) {
                activePieces_.push_back(piece.get());
            }
        }
    };
    if (buildings_ != nullptr) {
        for (Building& building : *buildings_) collect(building);
    }
    if (highway_ != nullptr) collect(highway_->building);
}

void CollapseSystem::update(float dt, const std::vector<RobotTarget>& robots) {
    if (dt <= 0.0f) return;

    // The active list never scans the full ~100k-piece world per frame: it is
    // rebuilt when a collapse is triggered internally, plus a slow periodic
    // rescan that catches pieces collapsed from outside the system (tests).
    rescanTimer_ -= dt;
    if (activeDirty_ || rescanTimer_ <= 0.0f) {
        rebuildActivePieces();
        activeDirty_ = false;
        rescanTimer_ = kActiveRescanInterval;
    }

    for (size_t i = 0; i < activePieces_.size();) {
        BuildingPiece& piece = *activePieces_[i];
        bool keep = true;

        if (piece.health <= 0.0f) {
            keep = false;  // died (shot / stepped on / failsafe): listeners ran
        } else if (piece.state == PieceState::Falling) {
            if (piece.fallDelay > 0.0f) {
                piece.fallDelay -= dt;
            } else {
                piece.velocity.y -= kGravity * dt;
                piece.center = Vector3Add(piece.center,
                                           Vector3Scale(piece.velocity, dt));
                piece.fallPitch += piece.spin.x * dt;
                piece.fallRoll += piece.spin.z * dt;

                // Settle flat on the ground: rest on the thinnest half-extent.
                const float restY =
                    std::min(std::min(piece.half.x, piece.half.y), piece.half.z) +
                    kRestMargin;
                if (piece.center.y <= restY) {
                    piece.center.y = restY;
                    piece.velocity = Vector3{};
                    piece.spin = Vector3{};
                    piece.state = PieceState::Fallen;
                } else {
                    damageRobotsUnder(piece, robots);
                }

                if (piece.center.y < kKillY) {
                    piece.health = 0.0f;  // failsafe: fell out of the world
                    if (arena_ != nullptr) arena_->markRayPieceDead(piece);
                    if (Building* owner = findOwner(&piece)) {
                        owner->markPieceLost(piece);
                    }
                    keep = false;
                } else if (arena_ != nullptr) {
                    arena_->syncRayPieceBounds(piece);
                }
            }
        } else if (piece.state == PieceState::Standing && piece.pillarCollapsePending) {
            if (piece.pillarCollapseDelay > 0.0f) {
                piece.pillarCollapseDelay = std::max(0.0f, piece.pillarCollapseDelay - dt);
            } else {
                const float bottomY = piece.center.y - piece.half.y;
                const float curTopY = piece.center.y + piece.half.y;
                piece.pillarCollapseVel += kGravity * dt;
                const float nextTopY =
                    std::max(piece.pillarTargetTopY, curTopY - piece.pillarCollapseVel * dt);
                constexpr float kMinPillarStubH = 0.28f;
                const float nextH = std::max(kMinPillarStubH, nextTopY - bottomY);
                piece.half.y = nextH * 0.5f;
                piece.center.y = bottomY + piece.half.y;
                if (arena_ != nullptr) arena_->syncRayPieceBounds(piece);
                if (piece.ownerCacheDirty != nullptr) *piece.ownerCacheDirty = true;

                if (nextTopY <= piece.pillarTargetTopY + 1e-3f) {
                    piece.pillarCollapsePending = false;
                    piece.pillarCollapseVel = 0.0f;
                    // Ground-floor collapse drops pillars all the way to foundation rubble;
                    // upper-floor collapse leaves intact standing pillars flush with that floor.
                    if (piece.pillarTargetTopY <= bottomY + kMinPillarStubH + 0.05f) {
                        piece.state = PieceState::Fallen;
                    } else {
                        keep = false;
                    }
                    damageSystem_.notifyNavigationChanged();
                }
            }
        } else if (piece.state == PieceState::Fallen) {
            crumbleIfSteppedOn(piece, robots);
            if (piece.health <= 0.0f) keep = false;
        } else {
            keep = false;  // returned to Standing (not expected): drop it
        }

        if (keep) {
            ++i;
        } else {
            activePieces_[i] = activePieces_.back();
            activePieces_.pop_back();
        }
    }
}
