#include "ai/AiTactics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/MatchConfig.hpp"
#include "robot/RobotFactory.hpp"
#include "weapons/LaserSystem.hpp"
#include "weapons/RocketSystem.hpp"
#include "world/Arena.hpp"

namespace {
constexpr float kCoverChestHeight = 1.9f;
constexpr float kAllyShotPadding = 0.45f;
constexpr float kClearShotSearchInterval = 0.7f;
constexpr float kBlockedShotMemory = 0.5f;
constexpr float kCoverLowThreshold = 0.30f;
constexpr float kCoverRecoveredThreshold = 0.55f;
constexpr float kAdvanceExitDistance = 18.0f;
constexpr float kEngageBreakDistance = 30.0f;
constexpr float kOrbitRadius = 13.0f;
constexpr float kTooCloseDistance = 7.0f;
constexpr float kFireRange = 45.0f;
constexpr float kPathRepathInterval = 0.7f;
constexpr float kPathRetargetDistance = 2.4f;
constexpr float kWaypointRadius = 0.9f;

// Strategic mobility triggers.
constexpr float kDodgeDashRange = 28.0f;   // aim-on-me dash replaces strafe
constexpr float kRetreatDashRange = 10.0f; // too-close escape dash
constexpr float kDashTriggerCooldown = 1.5f;
// Enemy SR1 scouts have higher base speed & dash fuel; keep their AI dash
// pacing much more restrained so they don't zip across fights constantly.
constexpr float kEnemySr1DashCooldown = 9.5f;
constexpr float kEnemySr1DashMinFuel = 0.90f;
constexpr float kEnemySr1DodgeDashRange = 14.0f;
constexpr float kJetRetreatRange = 14.0f;  // cornered Recharge rocket-away
constexpr float kJetRetreatFuel = 2.5f;
constexpr float kJetRetreatBurn = 1.5f;    // thrust seconds per retreat
constexpr float kJetRetreatCooldown = 6.0f;
constexpr float kHighGroundCooldown = 15.0f;
constexpr float kHighGroundMinHealth = 0.6f;
constexpr float kHighGroundMinDistance = 30.0f;

// Aim discipline.
constexpr float kLeadBoltSpeed = LaserSystem::kBoltSpeed;            // standard laser bolt speed (180 u/s)
constexpr float kRifleLeadBoltSpeed = LaserSystem::kRifleBoltSpeed;  // rifle laser bolt speed (+30% = 234 u/s)
constexpr float kLeadFactor = 0.85f;       // fraction of perfect lead
constexpr float kLeadMaxDistance = 6.0f;   // lead clamp (world units)
constexpr float kHeadHuntTime = 1.55f;      // target stillness before head shots
constexpr float kHeadHuntRange = 22.0f;
constexpr float kHeadSpeedThreshold = 1.5f;
constexpr float kAimDotFireGate = 0.985f;  // muzzle-on-target fire gate

// Search behavior.
constexpr float kInvestigateMemory = 8.0f;  // path to lastKnown before wandering
constexpr float kWanderPauseMin = 1.0f;     // random stop at a wander spot
constexpr float kWanderPauseSpan = 2.0f;

Vector3 horizontalForward(float yaw) {
    return Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
}
}  // namespace

void AiTactics::setMap(TacticalMap* map) {
    map_ = map;
    clearPath();
}

void AiTactics::noteHostileShot(const Vector3& position) {
    lastKnown_ = position;
    hasLastKnown_ = true;
    // A heard shot always sends the AI looking before it wanders again.
    investigateTimer_ = kInvestigateMemory;
}

void AiTactics::noteAttackedBy(const Damageable* attacker, const Vector3& position) {
    if (attacker == nullptr) return;
    provokedTarget_ = attacker;
    provokedTimer_ = 12.0f;
    targetEntity_ = attacker;
    lastKnown_ = position;
    hasLastKnown_ = true;
    investigateTimer_ = kInvestigateMemory;
    // Zero cooldown so an AI fired upon by the player returns fire immediately.
    fireCooldown_ = 0.0f;
}

void AiTactics::setSearchCenter(const Vector3& center) {
    searchCenter_ = center;
    hasSearchCenter_ = true;
    // Re-pick the wander destination inside the new area.
    hasSearchSweepTarget_ = false;
    searchPauseTimer_ = 0.0f;
}

void AiTactics::setSearchAnchor(const Vector3& position) {
    searchAnchor_ = flatten(position);
}

void AiTactics::noteAllyBlockedShot() {
    allyBlockedTimer_ = kBlockedShotMemory;
    hasRepositionTarget_ = false;
    repositionSearchTimer_ = 0.0f;
}

float AiTactics::distanceXz(const Vector3& a, const Vector3& b) {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

Vector3 AiTactics::flatten(const Vector3& v) { return Vector3{v.x, 0.0f, v.z}; }

Vector3 AiTactics::normalizeXz(const Vector3& v) {
    const Vector3 flat = flatten(v);
    const float length = Vector3Length(flat);
    if (length < 1e-5f) return Vector3{};
    return Vector3Scale(flat, 1.0f / length);
}

void AiTactics::clearPath() {
    path_.clear();
    pathIndex_ = 0;
    pathDestination_ = Vector3{};
    hasPathDestination_ = false;
    pathValid_ = false;
    repathTimer_ = 0.0f;
}

void AiTactics::enterState(AiState state, const AiSelfSnapshot& self,
                           const AiTargetSnapshot& player) {
    state_ = state;
    stateTimer_ = 0.0f;
    peekCycle_ = 0.0f;
    strafeTimer_ = 0.0f;
    clearPath();

    switch (state_) {
        case AiState::TakeCover:
            hasCover_ = findCover(self, player);
            hasPeek_ = false;
            if (!hasCover_) {
                state_ = AiState::Recharge;
                stateTimer_ = 0.0f;
            }
            break;
        case AiState::Peek:
            hasCover_ = hasCover_ || findCover(self, player);
            if (!hasCover_) {
                state_ = AiState::Recharge;
                stateTimer_ = 0.0f;
            } else {
                (void)refreshPeek(player);
            }
            break;
        case AiState::Flank:
            hasFlank_ = findFlank(self, player);
            flankCooldown_ = 8.5f;
            if (!hasFlank_) {
                state_ = AiState::Engage;
                stateTimer_ = 0.0f;
            }
            break;
        case AiState::Recharge:
            burstRemaining_ = 0;
            break;
        case AiState::Reposition:
            hasRepositionTarget_ = false;
            repositionSearchTimer_ = 0.0f;
            break;
        case AiState::Search:
            hasSearchSweepTarget_ = false;
            // A recent sighting/heard shot: investigate before wandering.
            investigateTimer_ = hasLastKnown_ ? kInvestigateMemory : 0.0f;
            break;
        default:
            break;
    }

    if (state_ == AiState::Engage) {
        strafeSide_ = (strafeSide_ >= 0) ? -1 : 1;
    }
}

bool AiTactics::findCover(const AiSelfSnapshot& self, const AiTargetSnapshot& player) {
    if (self.position.y < -1.0f) return false;
    if (!map_->ready() || !map_->isWalkable(self.position)) return false;

    const Vector3 playerChest =
        Vector3Add(player.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
    map_->queryCoverPoints(player.position, 55.0f, coverQueryScratch_);
    coverCandidatesScratch_.clear();

    for (const TacticalMap::CoverPoint& cover : coverQueryScratch_) {
        const float distancePlayer = distanceXz(cover.position, player.position);
        if (distancePlayer < 6.0f || distancePlayer > 55.0f) continue;
        const float distanceSelf = distanceXz(cover.position, self.position);
        if (distanceSelf > 65.0f) continue;
        if (!map_->isWalkable(cover.position)) continue;

        const Vector3 coverChest =
            Vector3Add(cover.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
        if (map_->lineOfSight(coverChest, playerChest)) continue;

        const float score = cover.quality * 8.0f + std::min(distancePlayer, 30.0f) * 0.08f -
                            distanceSelf * 0.07f;
        coverCandidatesScratch_.push_back(CoverCandidate{cover.position, score});
    }

    std::sort(coverCandidatesScratch_.begin(), coverCandidatesScratch_.end(),
              [](const CoverCandidate& a, const CoverCandidate& b) { return a.score > b.score; });

    const int attempts = std::min<int>(static_cast<int>(coverCandidatesScratch_.size()), 3);
    for (int i = 0; i < attempts; ++i) {
        if (map_->findPath(self.position, coverCandidatesScratch_[static_cast<size_t>(i)].point,
                           testPathScratch_, /*maxExpansions=*/900)) {
            cover_ = coverCandidatesScratch_[static_cast<size_t>(i)].point;
            hasCover_ = true;
            return true;
        }
    }
    return false;
}

bool AiTactics::findFlank(const AiSelfSnapshot& self, const AiTargetSnapshot& player) {
    if (self.position.y < -1.0f) return false;
    if (!map_->ready()) return false;

    Vector3 playerForward = normalizeXz(player.aimDirection);
    if (Vector3LengthSqr(playerForward) < 1e-5f) playerForward = horizontalForward(player.yaw);

    const Vector3 playerChest =
        Vector3Add(player.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
    map_->queryCoverPoints(player.position, 30.0f, coverQueryScratch_);
    coverCandidatesScratch_.clear();

    for (const TacticalMap::CoverPoint& cover : coverQueryScratch_) {
        const Vector3 toCandidate = normalizeXz(Vector3Subtract(cover.position, player.position));
        if (Vector3LengthSqr(toCandidate) < 1e-5f) continue;
        const float angleDot = Vector3DotProduct(playerForward, toCandidate);
        // 60-120 degrees off the target's aim direction: |cos| < 0.5.
        if (std::fabs(angleDot) >= 0.5f) continue;

        const float distancePlayer = distanceXz(cover.position, player.position);
        if (distancePlayer < 8.0f || distancePlayer > 30.0f) continue;
        const float distanceSelf = distanceXz(cover.position, self.position);
        if (distanceSelf > 50.0f) continue;
        if (!map_->isWalkable(cover.position)) continue;

        const Vector3 coverChest =
            Vector3Add(cover.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
        if (!map_->lineOfSight(coverChest, playerChest)) continue;

        const float score = cover.quality * 6.0f + (30.0f - distancePlayer) * 0.10f -
                            distanceSelf * 0.05f;
        coverCandidatesScratch_.push_back(CoverCandidate{cover.position, score});
    }

    std::sort(coverCandidatesScratch_.begin(), coverCandidatesScratch_.end(),
              [](const CoverCandidate& a, const CoverCandidate& b) { return a.score > b.score; });

    const int attempts = std::min<int>(static_cast<int>(coverCandidatesScratch_.size()), 3);
    for (int i = 0; i < attempts; ++i) {
        if (map_->findPath(self.position, coverCandidatesScratch_[static_cast<size_t>(i)].point,
                           testPathScratch_, /*maxExpansions=*/900)) {
            flank_ = coverCandidatesScratch_[static_cast<size_t>(i)].point;
            hasFlank_ = true;
            return true;
        }
    }

    // No suitable building cover: orbit to the player's side in the open.
    const Vector3 right{playerForward.z, 0.0f, -playerForward.x};
    for (const int side : {-1, 1}) {
        const Vector3 point =
            Vector3Add(player.position, Vector3Scale(right, static_cast<float>(side) * 15.0f));
        if (!map_->isWalkable(point)) continue;
        if (!map_->findPath(self.position, point, testPathScratch_, /*maxExpansions=*/700)) continue;
        flank_ = point;
        hasFlank_ = true;
        return true;
    }
    return false;
}

bool AiTactics::refreshPeek(const AiTargetSnapshot& player) {
    if (!hasCover_) {
        hasPeek_ = false;
        return false;
    }
    const auto peek = map_->findPeekPoint(cover_, player.position);
    if (!peek) {
        hasPeek_ = false;
        return false;
    }
    peek_ = *peek;
    hasPeek_ = true;
    return true;
}

bool AiTactics::allyBlocksShot(const AiSelfSnapshot& self, const Vector3& from,
                               const Vector3& targetPosition,
                               const std::vector<AiTargetSnapshot>& targets,
                               const AiTargetSnapshot** blockerOut) const {
    if (blockerOut != nullptr) *blockerOut = nullptr;

    const float segmentLength = distanceXz(from, targetPosition);
    if (segmentLength < 1e-3f) return false;
    const Vector3 direction = normalizeXz(Vector3Subtract(targetPosition, from));
    const float padding = self.radius + kAllyShotPadding;

    for (const AiTargetSnapshot& ally : targets) {
        if (ally.entity == nullptr || ally.dead || ally.teamId != self.teamId) continue;
        if (ally.entity == self.entity) continue;

        const Vector3 offset = flatten(Vector3Subtract(ally.position, from));
        const float along = offset.x * direction.x + offset.z * direction.z;
        if (along <= 0.05f || along >= segmentLength) continue;
        const float lateral = std::fabs(offset.x * direction.z - offset.z * direction.x);
        if (lateral > padding) continue;

        if (blockerOut != nullptr) *blockerOut = &ally;
        return true;
    }
    return false;
}

std::optional<Vector3> AiTactics::findClearShotPoint(
    const AiSelfSnapshot& self, const Vector3& targetPosition,
    const std::vector<AiTargetSnapshot>& targets,
    const AiTargetSnapshot* blocker) const {
    if (map_ == nullptr || !map_->ready()) return std::nullopt;

    const Vector3 toTarget = normalizeXz(Vector3Subtract(targetPosition, self.position));
    if (Vector3LengthSqr(toTarget) < 1e-5f) return std::nullopt;
    const Vector3 right{toTarget.z, 0.0f, -toTarget.x};

    int preferredSide = 1;
    if (blocker != nullptr) {
        const Vector3 blockerOffset = flatten(Vector3Subtract(blocker->position, self.position));
        if (blockerOffset.x * right.x + blockerOffset.z * right.z > 0.0f) preferredSide = -1;
    }

    const Vector3 targetChest =
        Vector3Add(targetPosition, Vector3{0.0f, kCoverChestHeight, 0.0f});
    int aStarProbes = 0;
    const float sideDistances[] = {2.5f, 4.0f, 5.5f, 7.0f};
    for (int pass = 0; pass < 2; ++pass) {
        const int side = pass == 0 ? preferredSide : -preferredSide;
        for (const float distance : sideDistances) {
            const Vector3 candidate = Vector3Add(
                self.position, Vector3Scale(right, static_cast<float>(side) * distance));
            if (!map_->isWalkable(candidate)) continue;
            const Vector3 candidateChest =
                Vector3Add(candidate, Vector3{0.0f, kCoverChestHeight, 0.0f});
            if (!map_->lineOfSight(candidateChest, targetChest)) continue;
            if (allyBlocksShot(self, candidate, targetPosition, targets)) continue;
            if (map_->isWalkableLine(self.position, candidate)) return candidate;
            if (aStarProbes < 2) {
                ++aStarProbes;
                if (map_->findPath(self.position, candidate, testPathScratch_,
                                   /*maxExpansions=*/450)) {
                    return candidate;
                }
            }
        }
    }

    for (const float distance : {3.0f, 5.0f}) {
        const Vector3 candidate =
            Vector3Subtract(self.position, Vector3Scale(toTarget, distance));
        if (!map_->isWalkable(candidate)) continue;
        const Vector3 candidateChest =
            Vector3Add(candidate, Vector3{0.0f, kCoverChestHeight, 0.0f});
        if (!map_->lineOfSight(candidateChest, targetChest)) continue;
        if (allyBlocksShot(self, candidate, targetPosition, targets)) continue;
        if (map_->isWalkableLine(self.position, candidate)) return candidate;
        if (aStarProbes < 2) {
            ++aStarProbes;
            if (map_->findPath(self.position, candidate, testPathScratch_,
                               /*maxExpansions=*/450)) {
                return candidate;
            }
        }
    }

    return std::nullopt;
}

Vector3 AiTactics::navigateTo(const Vector3& destination, const AiSelfSnapshot& self) {
    if (self.position.y < -1.0f && destination.y < -1.0f) {
        // Underground basement hall: steer directly instead of querying surface A*.
        const float dx = destination.x - self.position.x;
        const float dz = destination.z - self.position.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        if (dist < 0.8f) return Vector3{};
        return Vector3{dx / dist, 0.0f, dz / dist};
    }
    Vector3 target = destination;
    // Snap within the destination's own layer: a deck point must not fall
    // back to the ground below it.
    const bool elevatedTarget = map_->isElevatedPosition(target);
    const bool walkable = elevatedTarget ? map_->isWalkableElevated(target)
                                         : map_->isWalkable(target);
    if (!walkable) {
        const auto snapped = elevatedTarget ? map_->snapToWalkableElevated(target)
                                            : map_->snapToWalkable(target);
        if (!snapped) return Vector3{};
        target = *snapped;
    }
    if (distanceXz(self.position, target) < 0.8f) return Vector3{};

    const bool retarget = !hasPathDestination_ || repathTimer_ <= 0.0f ||
                          distanceXz(target, pathDestination_) > kPathRetargetDistance;
    if (retarget) {
        testPathScratch_.clear();
        const bool ok = map_->ready() && map_->findPath(self.position, target, testPathScratch_);
        if (ok) {
            path_.swap(testPathScratch_);
            pathDestination_ = target;
            hasPathDestination_ = true;
            repathTimer_ = kPathRepathInterval;
            pathIndex_ = 0;
            pathValid_ = true;
        } else if (pathValid_ && pathIndex_ < path_.size()) {
            // Budget spent this frame: continue along the existing path and retry soon.
            repathTimer_ = 0.12f;
        } else {
            pathValid_ = false;
            path_.clear();
            repathTimer_ = 0.15f;
        }
    }
    return followPath(self);
}

bool AiTactics::updateHighGroundSeek(const AiSelfSnapshot& self, Vector3& move) {
    if (seekingHighGround_) {
        move = navigateTo(highGroundTarget_, self);
        if (self.elevated || Vector3LengthSqr(move) < 1e-6f || stateTimer_ > 10.0f) {
            // Arrived on the deck (or gave up): hand movement back.
            seekingHighGround_ = false;
            highGroundTimer_ = kHighGroundCooldown;
            return false;
        }
        return true;
    }
    if (highGroundTimer_ > 0.0f) return false;
    if (const auto deckPoint = map_->deckPointNear(self.position)) {
        seekingHighGround_ = true;
        highGroundTarget_ = *deckPoint;
        move = navigateTo(highGroundTarget_, self);
        return true;
    }
    highGroundTimer_ = kHighGroundCooldown;
    return false;
}

Vector3 AiTactics::followPath(const AiSelfSnapshot& self) const {
    if (!pathValid_ || path_.empty()) return Vector3{};
    if (pathIndex_ >= path_.size()) return Vector3{};

    while (pathIndex_ < path_.size() &&
           distanceXz(self.position, path_[pathIndex_]) < kWaypointRadius) {
        ++pathIndex_;
    }
    if (pathIndex_ >= path_.size()) return Vector3{};
    return normalizeXz(Vector3Subtract(path_[pathIndex_], self.position));
}

AiIntent AiTactics::update(float dt, const AiSelfSnapshot& self,
                           const std::vector<AiTargetSnapshot>& targets, AiLod lod) {
    lod_ = lod;
    intent_ = AiIntent{};
    intent_.state = state_;
    debug_ = AiDebugInfo{};
    if (dt < 0.0f) dt = 0.0f;
    if (map_ == nullptr) {
        debug_.state = state_;
        return intent_;
    }

    stateTimer_ += dt;
    aimTime_ += dt;
    fireCooldown_ = std::max(0.0f, fireCooldown_ - dt);
    flankCooldown_ = std::max(0.0f, flankCooldown_ - dt);
    evadeCooldown_ = std::max(0.0f, evadeCooldown_ - dt);
    evadeTimer_ = std::max(0.0f, evadeTimer_ - dt);
    repathTimer_ = std::max(0.0f, repathTimer_ - dt);
    repositionSearchTimer_ = std::max(0.0f, repositionSearchTimer_ - dt);
    allyBlockedTimer_ = std::max(0.0f, allyBlockedTimer_ - dt);
    dashTriggerCooldown_ = std::max(0.0f, dashTriggerCooldown_ - dt);
    jetRetreatCooldown_ = std::max(0.0f, jetRetreatCooldown_ - dt);
    highGroundTimer_ = std::max(0.0f, highGroundTimer_ - dt);
    cachedLosTimer_ = std::max(0.0f, cachedLosTimer_ - dt);
    if (provokedTimer_ > 0.0f) {
        provokedTimer_ = std::max(0.0f, provokedTimer_ - dt);
        if (provokedTimer_ <= 0.0f) provokedTarget_ = nullptr;
    }
    if (jetRetreating_) {
        jetRetreatTimer_ -= dt;
    }

    const Vector3 selfChest =
        Vector3Add(self.position, Vector3{0.0f, kCoverChestHeight, 0.0f});

    // Panic state (20% chance for 20s when an AI robot's shields hit 0 in New Game):
    // attack the nearest living AI robot inside detection range (even same-team AI),
    // or crouch completely still if no AI robot is nearby.
    if (self.panicking && self.health > 0.0f) {
        state_ = AiState::Panic;
        intent_.state = AiState::Panic;
        debug_.state = AiState::Panic;
        debug_.lod = lod_;

        const float detectRange =
            (self.robotClass == RobotClass::Titan) ? RocketSystem::kArtilleryMaxRange
                                                   : kSensorRange;
        const AiTargetSnapshot* bestVisibleAi = nullptr;
        const AiTargetSnapshot* bestNearbyAi = nullptr;
        float bestVisibleDist = 1e30f;
        float bestNearbyDist = 1e30f;

        for (const AiTargetSnapshot& candidate : targets) {
            if (candidate.entity == nullptr || candidate.entity == self.entity) continue;
            if (candidate.dead || candidate.isPlayer) continue;
            const float distance = distanceXz(self.position, candidate.position);
            if (distance > detectRange) continue;

            if (distance < bestNearbyDist) {
                bestNearbyDist = distance;
                bestNearbyAi = &candidate;
            }
            const Vector3 targetChest =
                Vector3Add(candidate.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
            if (map_->lineOfSight(selfChest, targetChest) && distance < bestVisibleDist) {
                bestVisibleDist = distance;
                bestVisibleAi = &candidate;
            }
        }

        const AiTargetSnapshot* panicTarget =
            (bestVisibleAi != nullptr) ? bestVisibleAi : bestNearbyAi;
        if (panicTarget != nullptr) {
            const bool hasLos = (bestVisibleAi != nullptr);
            const float dist = hasLos ? bestVisibleDist : bestNearbyDist;
            targetEntity_ = panicTarget->entity;
            lastKnown_ = panicTarget->position;
            hasLastKnown_ = true;
            timeSinceSeen_ = 0.0f;

            const RobotPart aimPart = chooseTargetPart(self, *panicTarget, dist, dt);
            const Vector3 aimBase = targetPartAimPoint(*panicTarget, aimPart);
            const float boltSpeed =
                (self.weaponRange >= 300.0f) ? kRifleLeadBoltSpeed : kLeadBoltSpeed;
            const float leadTime = std::min(dist / boltSpeed, 0.5f) * kLeadFactor;
            Vector3 leadOffset = Vector3Scale(panicTarget->velocity, leadTime);
            const float leadLen = Vector3Length(leadOffset);
            if (leadLen > kLeadMaxDistance && leadLen > 1e-4f) {
                leadOffset = Vector3Scale(leadOffset, kLeadMaxDistance / leadLen);
            }
            intent_.aimedPart = aimPart;
            intent_.aimPoint = Vector3Add(aimBase, leadOffset);
            intent_.armRaise = 1.0f;
            intent_.crouch = false;

            const Vector3 toTarget = normalizeXz(Vector3Subtract(panicTarget->position, self.position));
            if (hasLos) {
                clearPath();
                const float desiredMax = std::min(self.weaponRange * 0.85f, kFireRange * 0.85f);
                if (dist > desiredMax) {
                    intent_.moveDir = toTarget;
                } else if (dist < kTooCloseDistance) {
                    intent_.moveDir = Vector3Scale(toTarget, -1.0f);
                } else {
                    const float strafeSign = ((static_cast<int>(aimTime_ * 0.7f) & 1) == 0) ? 1.0f : -1.0f;
                    intent_.moveDir = Vector3{-toTarget.z * strafeSign, 0.0f, toTarget.x * strafeSign};
                }
                const Vector3 fwd = horizontalForward(self.yaw);
                const float aimDot = fwd.x * toTarget.x + fwd.z * toTarget.z;
                if (dist <= self.weaponRange && fireCooldown_ <= 0.0f && aimDot >= 0.85f) {
                    intent_.fire = true;
                    fireCooldown_ = 0.28f;
                }
                if (self.hasShoulderRockets && dist <= 180.0f && aimDot >= 0.88f) {
                    intent_.fireRocket = true;
                }
                if (self.hasArtillery && dist >= 35.0f &&
                    dist <= RocketSystem::kArtilleryMaxRange && aimDot >= 0.88f) {
                    intent_.fireArtillery = true;
                    intent_.artilleryTarget = panicTarget->position;
                }
            } else {
                intent_.moveDir = navigateTo(panicTarget->position, self);
            }

            debug_.hasTarget = true;
            debug_.targetVisible = hasLos;
            debug_.targetIsPlayer = false;
            debug_.targetTeam = panicTarget->teamId;
            debug_.distanceToTarget = dist;
            debug_.hasLastKnown = true;
            debug_.lastKnown = panicTarget->position;
            debug_.pathValid = !path_.empty();
            debug_.pathNodes = static_cast<int>(path_.size());
        } else {
            // No other AI robot within detection radius: crouch completely still.
            targetEntity_ = nullptr;
            clearPath();
            intent_.moveDir = Vector3{};
            intent_.crouch = true;
            intent_.armRaise = 0.0f;
            intent_.fire = false;
            intent_.fireRocket = false;
            intent_.fireArtillery = false;
            const Vector3 fwd = horizontalForward(self.yaw);
            intent_.aimPoint = Vector3Add(self.position, Vector3{fwd.x * 12.0f, 1.4f, fwd.z * 12.0f});
            debug_.crouching = true;
        }
        return intent_;
    } else if (state_ == AiState::Panic) {
        // Panic timer expired: cleanly return to normal tactical behavior.
        state_ = AiState::Search;
        intent_.state = AiState::Search;
        targetEntity_ = nullptr;
        clearPath();
    }

    const AiTargetSnapshot* current = nullptr;
    const AiTargetSnapshot* bestVisible = nullptr;   // LOS: can fire
    const AiTargetSnapshot* bestDetected = nullptr;  // LOS or movement sensor
    bool currentVisible = false;
    bool currentDetected = false;
    float bestVisibleScore = 1e30f;
    float bestDetectedScore = 1e30f;

    for (const AiTargetSnapshot& candidate : targets) {
        if (candidate.entity == nullptr || candidate.teamId == self.teamId) continue;
        if (candidate.dead) continue;

        const bool isCurrent = candidate.entity == targetEntity_;
        if (isCurrent) current = &candidate;

        const float distance = distanceXz(self.position, candidate.position);
        const Vector3 targetChest =
            Vector3Add(candidate.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
        // Detection envelope: human players are detected out to
        // kPlayerDetectionRange (125u), AI-vs-AI uses kSensorRange (75u).
        // Titan Class towers over the city with long-range radar out to its
        // 500u artillery range. When fired upon (provokedTarget_), extend
        // sight to full weapon range so the AI immediately counter-attacks.
        const bool provokedBy =
            provokedTimer_ > 0.0f && candidate.entity == provokedTarget_;
        const bool isTitanPlayer =
            self.robotClass == RobotClass::Titan && candidate.isPlayer;
        const float detectRange =
            isTitanPlayer
                ? RocketSystem::kArtilleryMaxRange
                : (candidate.isPlayer ? kPlayerDetectionRange : kSensorRange);
        const float sightRange =
            provokedBy ? std::max(detectRange, self.weaponRange) : detectRange;
        const float score = distance - (candidate.isPlayer ? 2.0f : 0.0f);
        bool los = false;
        if (distance <= sightRange && lod_ == AiLod::Active) {
            if (isCurrent && cachedLosEntity_ == candidate.entity && cachedLosTimer_ > 0.0f) {
                los = cachedLosResult_;
            } else if (isCurrent || bestVisible == nullptr || score < bestVisibleScore) {
                los = map_->lineOfSight(selfChest, targetChest);
                if (isCurrent) {
                    cachedLosEntity_ = candidate.entity;
                    cachedLosResult_ = los;
                    cachedLosTimer_ = 0.15f;
                }
            }
        }
        const float candidateSpeedSq =
            candidate.velocity.x * candidate.velocity.x +
            candidate.velocity.z * candidate.velocity.z;
        const bool sensed =
            provokedBy ||
            (isTitanPlayer && distance <= RocketSystem::kArtilleryMaxRange) ||
            (distance <= detectRange && candidateSpeedSq >= kMovingThreshold * kMovingThreshold);
        if (!los && !sensed) continue;

        if (isCurrent) {
            currentVisible = los;
            currentDetected = true;
        }
        if (los && (bestVisible == nullptr || score < bestVisibleScore)) {
            bestVisible = &candidate;
            bestVisibleScore = score;
        }
        if (bestDetected == nullptr || score < bestDetectedScore) {
            bestDetected = &candidate;
            bestDetectedScore = score;
        }
    }

    if (currentDetected) bestDetected = current;
    if (currentVisible) bestVisible = current;
    // Maneuvering runs on detection (LOS or sensor); firing stays LOS-gated.
    const AiTargetSnapshot* best = bestVisible != nullptr ? bestVisible : bestDetected;
    const bool playerVisible = bestVisible != nullptr;
    const bool playerDetected = best != nullptr;
    if (best != nullptr) {
        if (best->entity != targetEntity_) targetStationaryTime_ = 0.0f;
        targetEntity_ = best->entity;
        lastKnown_ = best->position;
        hasLastKnown_ = true;
        timeSinceSeen_ = 0.0f;
    } else {
        timeSinceSeen_ += dt;
        if (current == nullptr) targetEntity_ = nullptr;
    }

    if (self.health <= 0.0f) {
        debug_.state = state_;
        debug_.targetVisible = playerVisible;
        debug_.hasTarget = targetEntity_ != nullptr;
        return intent_;
    }

    AiTargetSnapshot threat{};
    if (best != nullptr) {
        threat = *best;
    } else if (current != nullptr) {
        threat = *current;
        threat.position = hasLastKnown_ ? lastKnown_ : current->position;
        threat.aimDirection = Vector3{};
        threat.yaw = 0.0f;
    } else {
        threat.position = hasLastKnown_ ? lastKnown_ : searchAnchor_;
        threat.aimDirection = Vector3{};
        threat.yaw = 0.0f;
    }

    const AiTargetSnapshot& player = threat;
    const Vector3 playerChest =
        Vector3Add(player.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
    const float distancePlayer = distanceXz(self.position, player.position);
    const float threatDistance = distanceXz(self.position, threat.position);
    // Head-hunt bookkeeping: how long the threat has been nearly still.
    const float threatSpeed =
        Vector3Length(Vector3{player.velocity.x, 0.0f, player.velocity.z});
    if (threatSpeed < kHeadSpeedThreshold) {
        targetStationaryTime_ += dt;
    } else {
        targetStationaryTime_ = 0.0f;
    }
    const bool threatElevated = player.position.y > 0.5f;
    const float healthRatio =
        self.maxHealth > 0.0f ? self.health / self.maxHealth : 0.0f;
    const float shieldRatio =
        self.maxShield > 0.0f ? self.shield / self.maxShield : 0.0f;
    const bool low = shieldRatio < kCoverLowThreshold || healthRatio < 0.35f;
    const bool recovered =
        shieldRatio >= kCoverRecoveredThreshold || self.maxShield <= 0.0f;

    const AiTargetSnapshot* blockingAlly = nullptr;
    if (playerVisible) {
        (void)allyBlocksShot(self, self.position, player.position, targets, &blockingAlly);
    }
    const bool shotBlocked =
        playerVisible && (blockingAlly != nullptr || allyBlockedTimer_ > 0.0f);

    AiState desired = state_;
    if (lod_ == AiLod::Dormant) {
        // Far from the fight: wander only. No cover/flank/engage machinery and
        // no pathfinding storms; promotion (approach, damage, heard shots)
        // restores the full tactical state machine.
        desired = AiState::Search;
    } else if (low) {
        if (state_ == AiState::TakeCover || state_ == AiState::Peek) {
            desired = recovered ? AiState::Engage : state_;
        } else if (state_ == AiState::Recharge) {
            if (recovered) {
                desired = AiState::Engage;
            } else if (stateTimer_ > 5.0f) {
                desired = AiState::TakeCover;
            }
        } else if (threatDistance > kTooCloseDistance) {
            desired = AiState::TakeCover;
        } else {
            desired = AiState::Recharge;
        }
    } else {
        if (state_ == AiState::TakeCover || state_ == AiState::Peek ||
            state_ == AiState::Recharge) {
            desired = AiState::Engage;
        } else if (playerDetected) {
            if (state_ == AiState::Flank) {
                if (stateTimer_ > 7.0f) desired = AiState::Engage;
            } else if (state_ == AiState::Advance) {
                desired = distancePlayer < kAdvanceExitDistance ? AiState::Engage
                                                                : AiState::Advance;
            } else if (state_ == AiState::Engage) {
                desired = distancePlayer > kEngageBreakDistance ? AiState::Advance
                                                                : AiState::Engage;
                if (desired == AiState::Engage && stateTimer_ > 4.0f &&
                    distancePlayer > 9.0f && flankCooldown_ <= 0.0f) {
                    enterState(AiState::Flank, self, threat);
                    desired = state_;
                }
            } else {
                desired = distancePlayer > 24.0f ? AiState::Advance : AiState::Engage;
            }
        } else {
            if (state_ == AiState::Flank && stateTimer_ < 7.0f) {
                desired = AiState::Flank;
            } else {
                desired = AiState::Search;
            }
        }
    }

    if (shotBlocked && lod_ != AiLod::Dormant &&
        (desired == AiState::Advance || desired == AiState::Engage ||
         desired == AiState::Peek || desired == AiState::Flank)) {
        desired = AiState::Reposition;
    }

    if (desired != state_) enterState(desired, self, threat);

    Vector3 move{};
    bool fireAllowed = false;

    switch (state_) {
        case AiState::Search: {
            // Battle-memory investigation: a recent sighting or heard shot
            // paths to the last-known position before the wander resumes.
            if (investigateTimer_ > 0.0f && hasLastKnown_) {
                investigateTimer_ -= dt;
                if (seekingHighGround_ && updateHighGroundSeek(self, move)) {
                    break;
                }
                move = navigateTo(lastKnown_, self);
                if (Vector3LengthSqr(move) < 1e-6f) {
                    // Fallback: if the exact elevated shot point wasn't directly
                    // reachable, seek the nearest ramp/deck point before giving up.
                    if (!self.elevated && lastKnown_.y > 0.5f &&
                        highGroundTimer_ <= 0.0f &&
                        updateHighGroundSeek(self, move)) {
                        break;
                    }
                    investigateTimer_ = 0.0f;  // arrived (or no path): wander
                }
                break;
            }

            // Wander: random moves and stops within the search radius of the
            // search center (the shared team area in team matches).
            if (searchPauseTimer_ > 0.0f) {
                searchPauseTimer_ -= dt;  // stand still and listen
                if (searchPauseTimer_ <= 0.0f) hasSearchSweepTarget_ = false;
                break;  // move stays zero
            }
            if (!hasSearchSweepTarget_) {
                for (int attempt = 0; attempt < 8 && !hasSearchSweepTarget_; ++attempt) {
                    const float angle =
                        static_cast<float>(GetRandomValue(0, 6283)) / 1000.0f;
                    const float dist = std::sqrt(
                        static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f) *
                        searchRadius_;
                    const Vector3 candidate{
                        searchCenter_.x + std::sin(angle) * dist, 0.0f,
                        searchCenter_.z + std::cos(angle) * dist};
                    if (const auto snapped = map_->snapToWalkable(candidate)) {
                        searchSweepTarget_ = *snapped;
                        hasSearchSweepTarget_ = true;
                    }
                }
                if (!hasSearchSweepTarget_) {
                    searchPauseTimer_ = kWanderPauseMin;  // nothing walkable: wait
                    break;
                }
            }
            move = navigateTo(searchSweepTarget_, self);
            if (Vector3LengthSqr(move) < 1e-6f) {
                // Reached the spot (or no path): pause, then pick another.
                hasSearchSweepTarget_ = false;
                searchPauseTimer_ =
                    kWanderPauseMin + static_cast<float>(GetRandomValue(0, 10000)) /
                                          10000.0f * kWanderPauseSpan;
            }
            break;
        }
        case AiState::Advance: {
            // Large & Titan Juggernauts intentionally march straight THROUGH city
            // buildings to reach and attack a detected player instead of detouring!
            const bool isJuggernaut =
                self.robotClass == RobotClass::Large || self.robotClass == RobotClass::Titan;
            if (isJuggernaut && playerDetected && player.isPlayer &&
                self.position.z < 344.0f && player.position.z < 344.0f) {
                move = normalizeXz(Vector3Subtract(threat.position, self.position));
                fireAllowed = playerVisible;
                break;
            }
            // High-ground maneuver in progress: climb the ramp.
            if (updateHighGroundSeek(self, move)) {
                fireAllowed = playerVisible;
                break;
            }
            // High-ground opportunism: when healthy and the fight is far,
            // occasionally claim the highway deck (paths up the ramp base).
            if (!self.elevated && !threatElevated &&
                healthRatio > kHighGroundMinHealth &&
                distancePlayer > kHighGroundMinDistance &&
                updateHighGroundSeek(self, move)) {
                fireAllowed = playerVisible;
                break;
            }
            move = navigateTo(threat.position, self);
            fireAllowed = playerVisible;
            break;
        }
        case AiState::Engage: {
            if (playerDetected) {
                // Large & Titan Juggernauts chasing a player ducked behind a building:
                // smash straight through the building to maintain attack!
                const bool isJuggernaut =
                    self.robotClass == RobotClass::Large || self.robotClass == RobotClass::Titan;
                if (isJuggernaut && player.isPlayer &&
                    !playerVisible && distancePlayer > kTooCloseDistance &&
                    self.position.z < 344.0f && player.position.z < 344.0f) {
                    move = normalizeXz(Vector3Subtract(player.position, self.position));
                    fireAllowed = false;
                    break;
                }
                if (self.elevated && !threatElevated && distancePlayer <= kFireRange) {
                    // Hold the high ground: strafe along the deck while
                    // firing down instead of descending to orbit.
                    strafeTimer_ += dt;
                    if (strafeTimer_ > 2.4f) {
                        strafeTimer_ = 0.0f;
                        strafeSide_ = -strafeSide_;
                    }
                    move = Vector3{0.0f, 0.0f, static_cast<float>(strafeSide_)};
                    fireAllowed = true;
                    break;
                }
                if (distancePlayer < kTooCloseDistance) {
                    const Vector3 away = normalizeXz(Vector3Subtract(self.position, player.position));
                    const Vector3 retreat = Vector3Add(self.position, Vector3Scale(away, 8.0f));
                    move = navigateTo(retreat, self);
                } else if (distancePlayer > 22.0f) {
                    move = navigateTo(player.position, self);
                } else {
                    strafeTimer_ += dt;
                    if (strafeTimer_ > 2.4f) {
                        strafeTimer_ = 0.0f;
                        strafeSide_ = -strafeSide_;
                    }
                    const Vector3 toPlayer =
                        normalizeXz(Vector3Subtract(player.position, self.position));
                    const Vector3 right{toPlayer.z, 0.0f, -toPlayer.x};
                    const Vector3 orbitPoint =
                        Vector3Add(player.position,
                                   Vector3Scale(right, static_cast<float>(strafeSide_) * kOrbitRadius));
                    move = navigateTo(orbitPoint, self);
                }
                fireAllowed = true;
            } else {
                move = navigateTo(threat.position, self);
            }
            break;
        }
        case AiState::TakeCover: {
            if (hasCover_) {
                move = navigateTo(cover_, self);
                if (distanceXz(self.position, cover_) < 1.6f && refreshPeek(threat)) {
                    enterState(AiState::Peek, self, threat);
                }
            }
            // While exposed running to cover, defend self with return fire.
            fireAllowed = playerVisible;
            break;
        }
        case AiState::Peek: {
            peekCycle_ += dt;
            if (!hasCover_) {
                enterState(AiState::Recharge, self, threat);
                break;
            }
            if (peekCycle_ < 1.6f) {
                move = navigateTo(hasPeek_ ? peek_ : cover_, self);
                fireAllowed = playerVisible && hasPeek_;
            } else if (peekCycle_ < 3.0f) {
                move = navigateTo(cover_, self);
            } else {
                peekCycle_ = 0.0f;
                (void)refreshPeek(threat);
                move = navigateTo(hasPeek_ ? peek_ : cover_, self);
            }
            break;
        }
        case AiState::Flank: {
            if (!hasFlank_) {
                enterState(AiState::Engage, self, threat);
                break;
            }
            if (distanceXz(self.position, flank_) < 1.4f || stateTimer_ > 7.0f) {
                enterState(AiState::Engage, self, threat);
            } else {
                move = navigateTo(flank_, self);
                const bool enemySr1 =
                    (self.robotClass == RobotClass::ScoutSR1 && self.teamId != kPlayerTeam);
                const float dashMinFuel =
                    enemySr1 ? kEnemySr1DashMinFuel : robotMove::kDashFuelCost;
                const float dashCd = enemySr1 ? kEnemySr1DashCooldown : kDashTriggerCooldown;
                // Burst across the danger zone: dash the open first stretch.
                if (stateTimer_ < 0.25f && self.dashFuel >= dashMinFuel &&
                    dashTriggerCooldown_ <= 0.0f && !self.dashing &&
                    Vector3LengthSqr(move) > 1e-6f &&
                    map_->isWalkable(Vector3Add(self.position, Vector3Scale(move, 3.0f)))) {
                    intent_.dash = true;
                    dashTriggerCooldown_ = dashCd;
                }
                fireAllowed = playerVisible;
            }
            break;
        }
        case AiState::Reposition: {
            if (!hasRepositionTarget_ || repositionSearchTimer_ <= 0.0f) {
                const auto clearPoint =
                    findClearShotPoint(self, player.position, targets, blockingAlly);
                hasRepositionTarget_ = clearPoint.has_value();
                if (hasRepositionTarget_) {
                    repositionTarget_ = *clearPoint;
                    repositionSearchTimer_ = kClearShotSearchInterval;
                } else {
                    repositionSearchTimer_ = kClearShotSearchInterval * 0.5f;
                }
            }
            if (hasRepositionTarget_) {
                move = navigateTo(repositionTarget_, self);
                const bool enemySr1 =
                    (self.robotClass == RobotClass::ScoutSR1 && self.teamId != kPlayerTeam);
                const float dashMinFuel =
                    enemySr1 ? kEnemySr1DashMinFuel : robotMove::kDashFuelCost;
                const float dashCd = enemySr1 ? kEnemySr1DashCooldown : kDashTriggerCooldown;
                // Dash to the clear firing point when it just opened up.
                if (stateTimer_ < 0.25f && self.dashFuel >= dashMinFuel &&
                    dashTriggerCooldown_ <= 0.0f && !self.dashing &&
                    Vector3LengthSqr(move) > 1e-6f &&
                    map_->isWalkable(Vector3Add(self.position, Vector3Scale(move, 3.0f)))) {
                    intent_.dash = true;
                    dashTriggerCooldown_ = dashCd;
                }
            }

            if (Vector3LengthSqr(move) < 1e-6f) {
                const Vector3 toPlayer =
                    normalizeXz(Vector3Subtract(player.position, self.position));
                if (Vector3LengthSqr(toPlayer) > 1e-5f) {
                    const Vector3 right{toPlayer.z, 0.0f, -toPlayer.x};
                    int side = strafeSide_;
                    if (blockingAlly != nullptr) {
                        const Vector3 offset =
                            flatten(Vector3Subtract(blockingAlly->position, self.position));
                        side = offset.x * right.x + offset.z * right.z > 0.0f ? -1 : 1;
                        strafeSide_ = side;
                    }
                    Vector3 step = Vector3Scale(right, static_cast<float>(side));
                    const Vector3 probe =
                        Vector3Add(self.position, Vector3Scale(step, 2.0f));
                    if (!map_->isWalkable(probe)) {
                        step = Vector3Negate(step);
                        strafeSide_ = -side;
                    }
                    if (map_->isWalkable(
                            Vector3Add(self.position, Vector3Scale(step, 2.0f)))) {
                        move = step;
                    }
                }
            }
            fireAllowed = false;
            break;
        }
        case AiState::Recharge: {
            Vector3 away = normalizeXz(Vector3Subtract(self.position, threat.position));
            if (Vector3LengthSqr(away) < 1e-5f) away = Vector3{0.0f, 0.0f, 1.0f};
            if (playerVisible) {
                // Exposed with zero/low shield: weave evasively while retreating
                // and keep firing back to defend itself instead of freezing/crouching.
                strafeTimer_ += dt;
                if (strafeTimer_ > 1.5f) {
                    strafeTimer_ = 0.0f;
                    strafeSide_ = -strafeSide_;
                }
                const Vector3 right{away.z, 0.0f, -away.x};
                const Vector3 weave = normalizeXz(Vector3Add(
                    Vector3Scale(away, 0.60f),
                    Vector3Scale(right, static_cast<float>(strafeSide_) * 0.80f)));
                const Vector3 evadeTarget =
                    Vector3Add(self.position, Vector3Scale(weave, 10.0f));
                move = navigateTo(evadeTarget, self);
                if (Vector3LengthSqr(move) < 1e-6f) move = weave;
                fireAllowed = true;
            } else {
                const Vector3 retreat = Vector3Add(self.position, Vector3Scale(away, 10.0f));
                move = navigateTo(retreat, self);
                fireAllowed = false;
            }
            // Retreat dash when the threat presses too close.
            const bool enemySr1 =
                (self.robotClass == RobotClass::ScoutSR1 && self.teamId != kPlayerTeam);
            const float dashMinFuel =
                enemySr1 ? kEnemySr1DashMinFuel : robotMove::kDashFuelCost;
            const float dashCd = enemySr1 ? kEnemySr1DashCooldown : kDashTriggerCooldown;
            if (distancePlayer < kRetreatDashRange &&
                self.dashFuel >= dashMinFuel &&
                dashTriggerCooldown_ <= 0.0f && !self.dashing &&
                Vector3LengthSqr(move) > 1e-6f) {
                intent_.dash = true;
                dashTriggerCooldown_ = dashCd;
            }
            break;
        }
        case AiState::Panic:
            break;
    }

    // Cornered rocket-away: in Recharge with a close threat, hop and burn the
    // jumpjets away from the threat while the shield recharges.
    if (jetRetreating_) {
        intent_.jetting = true;  // hold thrust while the burn lasts
        if (jetRetreatTimer_ <= 0.0f || self.grounded) {
            jetRetreating_ = false;
            jetRetreatTimer_ = 0.0f;
            jetRetreatCooldown_ = kJetRetreatCooldown;
        }
    } else if (state_ == AiState::Recharge && distancePlayer < kJetRetreatRange &&
               self.jetFuel >= kJetRetreatFuel && jetRetreatCooldown_ <= 0.0f &&
               self.grounded && !self.dashing) {
        intent_.jump = true;  // hop first; the burn sustains once airborne
        jetRetreating_ = true;
        jetRetreatTimer_ = kJetRetreatBurn;
    }

    // Anticipatory strafe: if the target's aim ray is already on the AI, step
    // sideways before the next hitscan volley lands. This is deliberately not
    // a post-hit dodge. When the aim is on the AI at close range the strafe
    // upgrades: a sideways dash while the charge is ready, otherwise a
    // vertical dodge jump (breaks chest-height hitscan for a beat).
    if (playerVisible && evadeCooldown_ <= 0.0f && (state_ == AiState::Engage ||
                                                    state_ == AiState::Advance ||
                                                    state_ == AiState::Flank ||
                                                    state_ == AiState::TakeCover ||
                                                    state_ == AiState::Recharge)) {
        Vector3 playerAim = normalizeXz(player.aimDirection);
        if (Vector3LengthSqr(playerAim) < 1e-5f) playerAim = horizontalForward(player.yaw);
        const Vector3 toSelf = normalizeXz(Vector3Subtract(self.position, player.position));
        if (Vector3DotProduct(playerAim, toSelf) > 0.985f && distancePlayer < 55.0f) {
            evadeSide_ = -evadeSide_;
            const Vector3 right{toSelf.z, 0.0f, -toSelf.x};
            evadeDirection_ = Vector3Scale(right, static_cast<float>(evadeSide_));
            if (!map_->isWalkable(Vector3Add(self.position, Vector3Scale(evadeDirection_, 2.0f)))) {
                evadeDirection_ = Vector3Negate(evadeDirection_);
            }
            if (map_->isWalkable(Vector3Add(self.position, Vector3Scale(evadeDirection_, 2.0f)))) {
                const bool enemySr1 =
                    (self.robotClass == RobotClass::ScoutSR1 && self.teamId != kPlayerTeam);
                const float dodgeRange = enemySr1 ? kEnemySr1DodgeDashRange : kDodgeDashRange;
                const float dodgeMinFuel =
                    enemySr1 ? kEnemySr1DashMinFuel : robotMove::kDashFuelCost;
                const bool dashCooldownOk = !enemySr1 || (dashTriggerCooldown_ <= 0.0f);
                if (distancePlayer < dodgeRange && dashCooldownOk &&
                    self.dashFuel >= dodgeMinFuel && !self.dashing) {
                    // Dodge-dash: ignite along the evade direction; hold the
                    // strafe move for the dash duration so the body commits.
                    evadeTimer_ = robotMove::kDashDuration;
                    evadeCooldown_ = enemySr1 ? 3.2f : 2.2f;
                    intent_.dash = true;
                    if (enemySr1) dashTriggerCooldown_ = kEnemySr1DashCooldown;
                } else if (!self.grounded || distancePlayer >= dodgeRange) {
                    // Airborne or far: the plain strafe still applies.
                    evadeTimer_ = 0.45f;
                    evadeCooldown_ = 2.2f;
                } else {
                    // Dash unavailable at close range: dodge-jump instead.
                    evadeTimer_ = 0.3f;
                    evadeCooldown_ = 2.2f;
                    intent_.jump = true;
                }
            }
        }
    }
    if (evadeTimer_ > 0.0f && playerVisible) {
        move = evadeDirection_;
        intent_.evading = true;
    }

    const bool isTitan = self.robotClass == RobotClass::Titan;
    const float maxFireRange =
        isTitan ? self.weaponRange : std::max(kFireRange, self.weaponRange * 0.92f);
    const bool canFire = playerVisible && fireAllowed && !shotBlocked &&
                         distancePlayer <= maxFireRange &&
                         state_ != AiState::Reposition && state_ != AiState::Search;
    if (isTitan) {
        // Titan dual rotary gatling guns sustain continuous 100 shots/sec fire
        // across their full 300-unit radius whenever the target is in view.
        if (canFire) {
            intent_.fire = true;
            fireCooldown_ = 0.0f;
        }
    } else if (canFire && fireCooldown_ <= 0.0f) {
        intent_.fire = true;
        if (burstRemaining_ > 0) {
            --burstRemaining_;
            fireCooldown_ = burstRemaining_ > 0 ? 0.14f : 0.85f;
        } else {
            burstRemaining_ = 1;
            fireCooldown_ = 0.14f;
        }
    }

    // Large Siege Titans fire rockets from their twin shoulder-mounted
    // launchers at the player when in line of sight (gated by AIRobot's
    // authoritative 5.0-second launcher cooldown passed via hasShoulderRockets).
    if (self.hasShoulderRockets && playerVisible && player.isPlayer && !shotBlocked &&
        state_ != AiState::Search &&
        distancePlayer >= 8.0f && distancePlayer <= 165.0f) {
        intent_.fireRocket = true;
    }

    // Titan Class right-shoulder Heavy Artillery Cannon: fires high-arcing
    // parabolic shells up to 500 units (can bombard over buildings even when
    // direct line-of-sight is blocked). Close-range self-blast avoidance and
    // safe firing-position repositioning are enforced directly in AIRobot.
    if (self.hasArtillery && playerDetected && player.isPlayer &&
        state_ != AiState::Search &&
        distancePlayer <= RocketSystem::kArtilleryMaxRange) {
        intent_.fireArtillery = true;
        const float estFlight = std::clamp(std::sqrt(distancePlayer * 0.072f), 0.85f, 6.2f);
        Vector3 artLead = Vector3Scale(player.velocity, estFlight * 0.45f);
        artLead.y = 0.0f;
        const float artLeadLen = Vector3Length(artLead);
        if (artLeadLen > 14.0f) artLead = Vector3Scale(artLead, 14.0f / artLeadLen);
        intent_.artilleryTarget = Vector3Add(player.position, artLead);
    }

    intent_.moveDir = normalizeXz(move);
    RobotPart chosenPart = RobotPart::Torso;
    Vector3 aimPoint = Vector3Add(player.position, Vector3{0.0f, player.torsoHeight, 0.0f});
    if (!playerDetected && hasLastKnown_) {
        aimPoint = Vector3Add(lastKnown_, Vector3{0.0f, player.torsoHeight, 0.0f});
    } else if (!playerDetected) {
        aimPoint = Vector3Add(
            Vector3Add(self.position, Vector3{0.0f, player.torsoHeight, 0.0f}),
            Vector3Scale(horizontalForward(self.yaw), 20.0f));
    } else {
        chosenPart = chooseTargetPart(self, player, distancePlayer, dt);
        aimPoint = targetPartAimPoint(player, chosenPart);

        const Vector3 toPlayer = normalizeXz(Vector3Subtract(player.position, self.position));
        const Vector3 right{toPlayer.z, 0.0f, -toPlayer.x};
        aimPoint = Vector3Add(aimPoint,
                              Vector3Scale(right, std::sin(aimTime_ * 2.7f) * 0.42f));
        aimPoint.y += std::cos(aimTime_ * 3.3f) * 0.24f;

        // Lead the shot: bolts fly at a fixed speed, so aim where a moving
        // target will be when one arrives (flattened, clamped).
        const float boltSpeed =
            (self.weaponRange >= 300.0f) ? kRifleLeadBoltSpeed : kLeadBoltSpeed;
        Vector3 lead = Vector3Scale(player.velocity,
                                    distancePlayer / boltSpeed * kLeadFactor);
        lead.y = 0.0f;
        const float leadLength = Vector3Length(lead);
        if (leadLength > kLeadMaxDistance) {
            lead = Vector3Scale(lead, kLeadMaxDistance / leadLength);
        }
        aimPoint = Vector3Add(aimPoint, lead);

        // Head-hunt still targets at fighting range (high-value intact head box).
        if (targetStationaryTime_ > kHeadHuntTime && distancePlayer < kHeadHuntRange &&
            !player.partDestroyed[static_cast<int>(RobotPart::Head)]) {
            chosenPart = RobotPart::Head;
            aimPoint = Vector3Add(targetPartAimPoint(player, RobotPart::Head), lead);
        }
    }
    intent_.aimPoint = aimPoint;
    intent_.aimedPart = chosenPart;
    intent_.state = state_;

    // Fire discipline: hold fire from a moving platform unless the muzzle is
    // roughly on target (the body yaw lags the intent while dashing/turning).
    if (intent_.fire && (self.dashing || !self.grounded)) {
        const Vector3 toAim = normalizeXz(Vector3Subtract(aimPoint, self.position));
        if (Vector3DotProduct(horizontalForward(self.yaw), toAim) < kAimDotFireGate) {
            intent_.fire = false;
        }
    }

    // Shoulder-aim pose while a fire window is open; hip-fire otherwise.
    intent_.armRaise = (playerVisible && fireAllowed) ? 1.0f : 0.0f;

    // Crouch ONLY when genuinely behind cover (not in enemy line of sight).
    // If exposed with 0/low shield, stay upright, keep dodging, and return fire!
    {
        bool crouch = false;
        if (self.grounded && !self.dashing && !playerVisible) {
            if (state_ == AiState::Peek && peekCycle_ >= 1.6f && hasCover_ &&
                distanceXz(self.position, cover_) < 2.0f) {
                crouch = true;  // hidden behind cover
            } else if (state_ == AiState::Recharge && stateTimer_ > 2.5f &&
                       distancePlayer > 12.0f) {
                // Out of line of sight behind cover: crouch and recharge shield.
                crouch = true;
                intent_.moveDir = Vector3{};
            }
        }
        if (intent_.fire) crouch = false;
        intent_.crouch = crouch;
    }

    debug_.state = state_;
    debug_.lod = lod_;
    debug_.targetVisible = playerVisible;
    debug_.hasTarget = targetEntity_ != nullptr;
    debug_.targetIsPlayer = player.isPlayer;
    debug_.targetTeam = player.teamId;
    debug_.hasLastKnown = hasLastKnown_;
    debug_.hasCover = hasCover_;
    debug_.hasPeek = hasPeek_;
    debug_.hasFlank = hasFlank_;
    debug_.pathValid = pathValid_;
    debug_.evading = intent_.evading;
    debug_.shotBlocked = shotBlocked;
    debug_.dashing = self.dashing || intent_.dash;
    debug_.jetting = intent_.jetting;
    debug_.crouching = intent_.crouch;
    debug_.elevated = self.elevated;
    debug_.lastKnown = lastKnown_;
    debug_.cover = cover_;
    debug_.peek = peek_;
    debug_.flank = flank_;
    debug_.destination = pathDestination_;
    debug_.pathNodes = static_cast<int>(path_.size());
    debug_.distanceToTarget = distancePlayer;
    debug_.timeSinceSeen = timeSinceSeen_;
    return intent_;
}

RobotPart AiTactics::chooseTargetPart(const AiSelfSnapshot& self,
                                      const AiTargetSnapshot& target,
                                      float distance, float dt) {
    if (!partAimSeeded_) {
        partAimSeeded_ = true;
        const uintptr_t addrMix =
            reinterpret_cast<uintptr_t>(this) ^
            (reinterpret_cast<uintptr_t>(self.entity) * static_cast<uintptr_t>(2654435761u));
        partAimRng_ = static_cast<uint32_t>(addrMix ^ (addrMix >> 17)) | 1u;
    }

    auto nextFloat01 = [&]() -> float {
        uint32_t x = partAimRng_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        partAimRng_ = x ? x : 0x9e3779b9u;
        return static_cast<float>(partAimRng_ & 0x00ffffffu) / 16777216.0f;
    };

    auto isPartAlive = [&](RobotPart p) -> bool {
        const int idx = static_cast<int>(p);
        return idx >= 0 && idx < kRobotPartCount && !target.partDestroyed[idx];
    };

    aimedPartTimer_ -= dt;
    const bool currentAlive = isPartAlive(aimedPart_);
    if (currentAlive && aimedPartTimer_ > 0.0f) {
        return aimedPart_;
    }

    // Count intact parts and distribute aim across all 6 body parts:
    // Torso, Head, ArmL, ArmR, LegL, LegR — strictly skipping destroyed parts.
    constexpr RobotPart kAllParts[kRobotPartCount] = {
        RobotPart::Head, RobotPart::Torso,
        RobotPart::ArmL, RobotPart::ArmR,
        RobotPart::LegL, RobotPart::LegR,
    };
    const float baseWeights[kRobotPartCount] = {
        0.045f,  // Head (rarely targeted directly so fire scatters across body/limbs)
        0.335f,  // Torso
        0.165f,  // ArmL
        0.165f,  // ArmR
        0.145f,  // LegL
        0.145f,  // LegR
    };

    int aliveCount = 0;
    for (int i = 0; i < kRobotPartCount; ++i) {
        if (isPartAlive(kAllParts[i])) ++aliveCount;
    }

    if (aliveCount <= 0) {
        aimedPart_ = RobotPart::Torso;
        aimedPartTimer_ = 0.6f;
        return aimedPart_;
    }

    float weights[kRobotPartCount]{};
    float totalWeight = 0.0f;
    for (int i = 0; i < kRobotPartCount; ++i) {
        if (!isPartAlive(kAllParts[i])) continue;
        float w = baseWeights[i];
        // Strongly prefer switching to a different intact part when cycling.
        if (aliveCount > 1 && kAllParts[i] == aimedPart_) {
            w *= 0.12f;
        }
        weights[i] = w;
        totalWeight += w;
    }

    RobotPart picked = aimedPart_;
    if (totalWeight > 1e-6f) {
        float roll = nextFloat01() * totalWeight;
        for (int i = 0; i < kRobotPartCount; ++i) {
            if (weights[i] <= 0.0f) continue;
            if (roll <= weights[i]) {
                picked = kAllParts[i];
                break;
            }
            roll -= weights[i];
            picked = kAllParts[i];
        }
    }

    aimedPart_ = picked;
    aimedPartTimer_ = 0.70f + nextFloat01() * 0.90f;
    return aimedPart_;
}

Vector3 AiTactics::targetPartAimPoint(const AiTargetSnapshot& target, RobotPart part) {
    const int idx = static_cast<int>(part);
    if (target.hasPartCenters && idx >= 0 && idx < kRobotPartCount) {
        return target.partCenters[idx];
    }

    // Fallback using target proportions & yaw (used in synthetic tests without a live rig).
    const float cy = std::cos(target.yaw);
    const float sy = std::sin(target.yaw);
    const Vector3 right{cy, 0.0f, -sy};

    switch (part) {
        case RobotPart::Head:
            return Vector3Add(target.position, Vector3{0.0f, target.headHeight, 0.0f});
        case RobotPart::Torso:
            return Vector3Add(target.position, Vector3{0.0f, target.torsoHeight, 0.0f});
        case RobotPart::ArmL:
            return Vector3Add(
                Vector3Add(target.position, Vector3{0.0f, target.torsoHeight * 0.96f, 0.0f}),
                Vector3Scale(right, -target.shoulderX));
        case RobotPart::ArmR:
            return Vector3Add(
                Vector3Add(target.position, Vector3{0.0f, target.torsoHeight * 0.96f, 0.0f}),
                Vector3Scale(right, target.shoulderX));
        case RobotPart::LegL:
            return Vector3Add(
                Vector3Add(target.position, Vector3{0.0f, target.legHeight * 0.56f, 0.0f}),
                Vector3Scale(right, -target.legOffsetX));
        case RobotPart::LegR:
            return Vector3Add(
                Vector3Add(target.position, Vector3{0.0f, target.legHeight * 0.56f, 0.0f}),
                Vector3Scale(right, target.legOffsetX));
        case RobotPart::None:
        case RobotPart::Count:
            break;
    }
    return Vector3Add(target.position, Vector3{0.0f, target.torsoHeight, 0.0f});
}
