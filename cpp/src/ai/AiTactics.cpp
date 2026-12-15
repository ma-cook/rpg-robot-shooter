#include "ai/AiTactics.hpp"

#include <algorithm>
#include <cmath>

#include "world/Arena.hpp"

namespace {
constexpr float kCoverChestHeight = 1.9f;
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

Vector3 horizontalForward(float yaw) {
    return Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
}
}  // namespace

void AiTactics::setWorld(const Arena* arena, const std::vector<Building>* buildings) {
    map_.configure(arena, buildings);
    clearPath();
}

void AiTactics::notePlayerShot(const Vector3& position) {
    lastKnown_ = position;
    hasLastKnown_ = true;
}

void AiTactics::setSearchAnchor(const Vector3& position) {
    searchAnchor_ = flatten(position);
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
                           const AiPlayerSnapshot& player) {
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
        case AiState::Search:
            hasSearchSweepTarget_ = false;
            break;
        default:
            break;
    }

    if (state_ == AiState::Engage) {
        strafeSide_ = (strafeSide_ >= 0) ? -1 : 1;
    }
}

bool AiTactics::findCover(const AiSelfSnapshot& self, const AiPlayerSnapshot& player) {
    if (!map_.ready() || !map_.isWalkable(self.position)) return false;

    const Vector3 playerChest =
        Vector3Add(player.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
    struct Candidate {
        Vector3 point;
        float score;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(map_.coverPoints().size());

    for (const TacticalMap::CoverPoint& cover : map_.coverPoints()) {
        const float distancePlayer = distanceXz(cover.position, player.position);
        if (distancePlayer < 6.0f || distancePlayer > 55.0f) continue;
        if (!map_.isWalkable(cover.position)) continue;

        const Vector3 coverChest =
            Vector3Add(cover.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
        if (map_.lineOfSight(coverChest, playerChest)) continue;

        const float distanceSelf = distanceXz(cover.position, self.position);
        if (distanceSelf > 65.0f) continue;
        const float score = cover.quality * 8.0f + std::min(distancePlayer, 30.0f) * 0.08f -
                            distanceSelf * 0.07f;
        candidates.push_back(Candidate{cover.position, score});
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

    std::vector<Vector3> testPath;
    const int attempts = std::min<int>(static_cast<int>(candidates.size()), 10);
    for (int i = 0; i < attempts; ++i) {
        if (map_.findPath(self.position, candidates[static_cast<size_t>(i)].point, testPath)) {
            cover_ = candidates[static_cast<size_t>(i)].point;
            hasCover_ = true;
            return true;
        }
    }
    return false;
}

bool AiTactics::findFlank(const AiSelfSnapshot& self, const AiPlayerSnapshot& player) {
    if (!map_.ready()) return false;

    Vector3 playerForward = normalizeXz(player.aimDirection);
    if (Vector3LengthSqr(playerForward) < 1e-5f) playerForward = horizontalForward(player.yaw);

    const Vector3 playerChest =
        Vector3Add(player.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
    struct Candidate {
        Vector3 point;
        float score;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(map_.coverPoints().size());

    for (const TacticalMap::CoverPoint& cover : map_.coverPoints()) {
        const Vector3 toCandidate = normalizeXz(Vector3Subtract(cover.position, player.position));
        if (Vector3LengthSqr(toCandidate) < 1e-5f) continue;
        const float angleDot = Vector3DotProduct(playerForward, toCandidate);
        // 60-120 degrees off the player's aim direction: |cos| < 0.5.
        if (std::fabs(angleDot) >= 0.5f) continue;

        const float distancePlayer = distanceXz(cover.position, player.position);
        if (distancePlayer < 8.0f || distancePlayer > 30.0f) continue;
        if (!map_.isWalkable(cover.position)) continue;

        const Vector3 coverChest =
            Vector3Add(cover.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
        if (!map_.lineOfSight(coverChest, playerChest)) continue;

        const float distanceSelf = distanceXz(cover.position, self.position);
        if (distanceSelf > 50.0f) continue;
        const float score = cover.quality * 6.0f + (30.0f - distancePlayer) * 0.10f -
                            distanceSelf * 0.05f;
        candidates.push_back(Candidate{cover.position, score});
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

    std::vector<Vector3> testPath;
    const int attempts = std::min<int>(static_cast<int>(candidates.size()), 12);
    for (int i = 0; i < attempts; ++i) {
        if (map_.findPath(self.position, candidates[static_cast<size_t>(i)].point, testPath)) {
            flank_ = candidates[static_cast<size_t>(i)].point;
            hasFlank_ = true;
            return true;
        }
    }

    // No suitable building cover: orbit to the player's side in the open.
    const Vector3 right{playerForward.z, 0.0f, -playerForward.x};
    for (const int side : {-1, 1}) {
        const Vector3 point =
            Vector3Add(player.position, Vector3Scale(right, static_cast<float>(side) * 15.0f));
        if (!map_.isWalkable(point)) continue;
        if (!map_.findPath(self.position, point, testPath)) continue;
        flank_ = point;
        hasFlank_ = true;
        return true;
    }
    return false;
}

bool AiTactics::refreshPeek(const AiPlayerSnapshot& player) {
    if (!hasCover_) {
        hasPeek_ = false;
        return false;
    }
    const auto peek = map_.findPeekPoint(cover_, player.position);
    if (!peek) {
        hasPeek_ = false;
        return false;
    }
    peek_ = *peek;
    hasPeek_ = true;
    return true;
}

Vector3 AiTactics::navigateTo(const Vector3& destination, const AiSelfSnapshot& self) {
    Vector3 target = destination;
    if (!map_.isWalkable(target)) {
        const auto snapped = map_.snapToWalkable(target);
        if (!snapped) return Vector3{};
        target = *snapped;
    }
    if (distanceXz(self.position, target) < 0.8f) return Vector3{};

    const bool retarget = !hasPathDestination_ || repathTimer_ <= 0.0f ||
                          distanceXz(target, pathDestination_) > kPathRetargetDistance;
    if (retarget) {
        pathDestination_ = target;
        hasPathDestination_ = true;
        repathTimer_ = kPathRepathInterval;
        pathIndex_ = 0;
        pathValid_ = map_.ready() && map_.findPath(self.position, target, path_);
        if (!pathValid_) path_.clear();
    }
    return followPath(self);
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
                           const AiPlayerSnapshot& player) {
    intent_ = AiIntent{};
    intent_.state = state_;
    debug_ = AiDebugInfo{};
    if (dt < 0.0f) dt = 0.0f;

    map_.refreshIfNeeded();

    stateTimer_ += dt;
    aimTime_ += dt;
    fireCooldown_ = std::max(0.0f, fireCooldown_ - dt);
    flankCooldown_ = std::max(0.0f, flankCooldown_ - dt);
    evadeCooldown_ = std::max(0.0f, evadeCooldown_ - dt);
    evadeTimer_ = std::max(0.0f, evadeTimer_ - dt);
    repathTimer_ = std::max(0.0f, repathTimer_ - dt);

    const Vector3 selfChest =
        Vector3Add(self.position, Vector3{0.0f, kCoverChestHeight, 0.0f});
    const Vector3 playerChest =
        Vector3Add(player.position, Vector3{0.0f, kCoverChestHeight, 0.0f});

    bool playerVisible = map_.lineOfSight(selfChest, playerChest);
    if (playerVisible && !player.dead) {
        lastKnown_ = player.position;
        hasLastKnown_ = true;
        timeSinceSeen_ = 0.0f;
    } else {
        playerVisible = false;
        timeSinceSeen_ += dt;
    }

    if (self.health <= 0.0f || player.dead) {
        debug_.state = state_;
        debug_.playerVisible = playerVisible;
        return intent_;
    }

    // Tactics only receive information the AI could plausibly know: when the
    // player is not visible, use the last-known position instead of tracking
    // them through walls.
    AiPlayerSnapshot threat = player;
    if (!playerVisible) {
        threat.position = hasLastKnown_ ? lastKnown_ : Vector3{0.0f, 0.0f, 0.0f};
        threat.aimDirection = Vector3{};
        threat.yaw = 0.0f;
    }

    const float distancePlayer = distanceXz(self.position, player.position);
    const float threatDistance = distanceXz(self.position, threat.position);
    const float healthRatio =
        self.maxHealth > 0.0f ? self.health / self.maxHealth : 0.0f;
    const float shieldRatio =
        self.maxShield > 0.0f ? self.shield / self.maxShield : 0.0f;
    const bool low = shieldRatio < kCoverLowThreshold || healthRatio < 0.35f;
    const bool recovered =
        shieldRatio >= kCoverRecoveredThreshold || self.maxShield <= 0.0f;

    AiState desired = state_;
    if (low) {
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
        } else if (playerVisible) {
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

    if (desired != state_) enterState(desired, self, threat);

    Vector3 move{};
    bool fireAllowed = false;

    switch (state_) {
        case AiState::Search: {
            // Head to the last sighting/heard gunshot. Before either exists,
            // sweep the match-start player area supplied by the game shell.
            const Vector3 anchor = hasLastKnown_ ? lastKnown_ : searchAnchor_;
            if (!hasSearchSweepTarget_ || distanceXz(searchSweepAnchor_, anchor) > 3.0f) {
                searchSweepAnchor_ = anchor;
                searchSweepTarget_ = anchor;
                searchSweepAngle_ = 0.0f;
                searchSweepTimer_ = 0.0f;
                hasSearchSweepTarget_ = true;
            }

            if (distanceXz(self.position, searchSweepTarget_) < 1.4f) {
                searchSweepTimer_ += dt;
                if (searchSweepTimer_ > 1.2f) {
                    searchSweepTimer_ = 0.0f;
                    searchSweepAngle_ += 1.1f;
                    const Vector3 next =
                        Vector3Add(anchor, Vector3{std::sin(searchSweepAngle_) * 9.0f, 0.0f,
                                                   std::cos(searchSweepAngle_) * 9.0f});
                    if (const auto snapped = map_.snapToWalkable(next)) {
                        searchSweepTarget_ = *snapped;
                    }
                }
            } else {
                searchSweepTimer_ = 0.0f;
            }
            move = navigateTo(searchSweepTarget_, self);
            break;
        }
        case AiState::Advance: {
            move = navigateTo(threat.position, self);
            fireAllowed = playerVisible;
            break;
        }
        case AiState::Engage: {
            if (playerVisible) {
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
                fireAllowed = playerVisible;
            }
            break;
        }
        case AiState::Recharge: {
            Vector3 away = normalizeXz(Vector3Subtract(self.position, threat.position));
            if (Vector3LengthSqr(away) < 1e-5f) away = Vector3{0.0f, 0.0f, 1.0f};
            const Vector3 retreat = Vector3Add(self.position, Vector3Scale(away, 10.0f));
            move = navigateTo(retreat, self);
            fireAllowed = false;
            break;
        }
    }

    // Anticipatory strafe: if the player's aim ray is already on the AI, step
    // sideways before the next hitscan volley lands. This is deliberately not
    // a post-hit dodge.
    if (playerVisible && evadeCooldown_ <= 0.0f && (state_ == AiState::Engage ||
                                                    state_ == AiState::Advance ||
                                                    state_ == AiState::Flank)) {
        Vector3 playerAim = normalizeXz(player.aimDirection);
        if (Vector3LengthSqr(playerAim) < 1e-5f) playerAim = horizontalForward(player.yaw);
        const Vector3 toSelf = normalizeXz(Vector3Subtract(self.position, player.position));
        if (Vector3DotProduct(playerAim, toSelf) > 0.985f && distancePlayer < 55.0f) {
            evadeSide_ = -evadeSide_;
            const Vector3 right{toSelf.z, 0.0f, -toSelf.x};
            evadeDirection_ = Vector3Scale(right, static_cast<float>(evadeSide_));
            if (!map_.isWalkable(Vector3Add(self.position, Vector3Scale(evadeDirection_, 2.0f)))) {
                evadeDirection_ = Vector3Negate(evadeDirection_);
            }
            if (map_.isWalkable(Vector3Add(self.position, Vector3Scale(evadeDirection_, 2.0f)))) {
                evadeTimer_ = 0.45f;
                evadeCooldown_ = 2.2f;
            }
        }
    }
    if (evadeTimer_ > 0.0f && playerVisible) {
        move = evadeDirection_;
        intent_.evading = true;
    }

    const bool canFire = playerVisible && fireAllowed && distancePlayer <= kFireRange &&
                         state_ != AiState::TakeCover && state_ != AiState::Recharge &&
                         state_ != AiState::Search;
    if (canFire && fireCooldown_ <= 0.0f) {
        intent_.fire = true;
        if (burstRemaining_ > 0) {
            --burstRemaining_;
            fireCooldown_ = burstRemaining_ > 0 ? 0.14f : 0.85f;
        } else {
            burstRemaining_ = 1;
            fireCooldown_ = 0.14f;
        }
    }

    intent_.moveDir = normalizeXz(move);
    Vector3 aimPoint = playerChest;
    if (!playerVisible && hasLastKnown_) {
        aimPoint = Vector3Add(lastKnown_, Vector3{0.0f, kCoverChestHeight, 0.0f});
    } else if (!playerVisible) {
        aimPoint = Vector3Add(selfChest, Vector3Scale(horizontalForward(self.yaw), 20.0f));
    } else {
        const Vector3 toPlayer = normalizeXz(Vector3Subtract(player.position, self.position));
        const Vector3 right{toPlayer.z, 0.0f, -toPlayer.x};
        aimPoint = Vector3Add(aimPoint,
                              Vector3Scale(right, std::sin(aimTime_ * 2.7f) * 0.14f));
    }
    intent_.aimPoint = aimPoint;
    intent_.state = state_;

    debug_.state = state_;
    debug_.playerVisible = playerVisible;
    debug_.hasLastKnown = hasLastKnown_;
    debug_.hasCover = hasCover_;
    debug_.hasPeek = hasPeek_;
    debug_.hasFlank = hasFlank_;
    debug_.pathValid = pathValid_;
    debug_.evading = intent_.evading;
    debug_.lastKnown = lastKnown_;
    debug_.cover = cover_;
    debug_.peek = peek_;
    debug_.flank = flank_;
    debug_.destination = pathDestination_;
    debug_.pathNodes = static_cast<int>(path_.size());
    debug_.distanceToPlayer = distancePlayer;
    debug_.timeSinceSeen = timeSinceSeen_;
    return intent_;
}
