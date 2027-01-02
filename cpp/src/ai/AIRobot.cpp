#include "ai/AIRobot.hpp"

#include "ai/TacticalMap.hpp"
#include "core/MatchConfig.hpp"
#include "weapons/LaserSystem.hpp"
#include "weapons/RocketSystem.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CollapseSystem.hpp"
#include "world/DebrisSystem.hpp"
#include "world/Highway.hpp"

namespace {
/** How quickly the pelvis turns toward the movement direction. */
constexpr float kPelvisTurnRate = 10.0f;
/** How quickly the arm stance blends between hip-fire and raised aim. */
constexpr float kRaiseBlendRate = 12.0f;
/** Per-frame movement below this counts as standing still. */
constexpr float kWalkMoveEpsilon = 0.001f;
constexpr float kAiThinkInterval = 0.10f;

// Spatial activation tiers: distance to the player at which a robot's
// simulation is reduced. Combat (damage taken, heard shots, non-Search
// tactical states) pins a robot to Active for kLodCombatMemory seconds, so
// only genuinely idle robots run the cheap tier.
constexpr float kLodActiveDistance = 200.0f;
constexpr float kLodCoarseDistance = 380.0f;
constexpr float kLodCombatMemory = 5.0f;
constexpr float kLodCoarseThinkScale = 3.0f;   // 10 Hz -> ~3.3 Hz
constexpr float kLodDormantThinkScale = 10.0f; // 10 Hz -> 1 Hz

/** How long the hit flash lasts (seconds). */
constexpr float kDamageFlashTime = 0.12f;
/** Chunks spawned when an arm shatters. */
constexpr int kArmDebrisCount = 8;
constexpr float kArmDebrisSize = 0.55f;

float wrapAngle(float angle) { return std::atan2(std::sin(angle), std::cos(angle)); }
}  // namespace

AIRobot::AIRobot(DamageSystem& damageSystem, DebrisSystem* debris,
                 RobotClass robotClass)
    : debris_(debris), damageSystem_(damageSystem), rig(buildForClass(robotClass)) {
    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = yaw;
    const RobotBuild& profile = build();
    health = profile.torsoHealth;
    shield = maxShield = profile.shield;
    energy = maxEnergy = profile.maxEnergy;
    energyRegenRate = profile.energyRegen;
    maxJumpjetFuel_ = profile.maxJumpjetFuel;
    jumpjetFuel_ = maxJumpjetFuel_;
    dashPart_ = profile.dashPart;
    dashFuel_ = canDash() ? profile.maxDashFuel : 0.0f;

    // Sectional health from the class profile (heavy has +30% on each part).
    parts[static_cast<int>(RobotPart::Torso)] = {health, health, false};
    parts[static_cast<int>(RobotPart::Head)] = {profile.headHealth, profile.headHealth, false};
    for (const RobotPart part : {RobotPart::ArmL, RobotPart::ArmR}) {
        parts[static_cast<int>(part)] = {profile.armHealth, profile.armHealth, false};
    }
    for (const RobotPart part : {RobotPart::LegL, RobotPart::LegR}) {
        parts[static_cast<int>(part)] = {profile.legHealth, profile.legHealth, false};
    }

    damageSystem.registerEntity(*this);
}

void AIRobot::setWorld(const Arena* arena, TacticalMap* map) {
    arena_ = arena;
    tacticalMap_ = map;
    tactics_.setMap(map);
}

void AIRobot::setMarchWaypoints(std::vector<Vector3> waypoints,
                                const Vector3& finalSearchCenter) {
    marchWaypoints_ = std::move(waypoints);
    marchIndex_ = 0;
    marchSearchCenter_ = finalSearchCenter;
    marchNavPath_.clear();
    marchNavIdx_ = 0;
    marchRepathTimer_ = 0.0f;
    setSearchAnchor(finalSearchCenter);
    setSearchCenter(finalSearchCenter);
    activeTimer_ = std::max(activeTimer_, 2.0f);
}

void AIRobot::setPatrolWaypoints(std::vector<Vector3> waypoints) {
    patrolWaypoints_ = std::move(waypoints);
    patrolIndex_ = 0;
}

void AIRobot::setCompanionMode(bool isCompanion, AllyCommandMode mode,
                               const Vector3& followPos,
                               const Damageable* priorityTarget,
                               const Vector3& factoryHome,
                               float arrivalRadius) {
    isCompanion_ = isCompanion;
    if (companionMode_ != mode) {
        companionMode_ = mode;
        companionNavPath_.clear();
        companionNavIdx_ = 0;
        companionRepathTimer_ = 0.0f;
    }
    companionFollowPos_ = followPos;
    companionArrivalRadius_ = std::max(1.5f, arrivalRadius);
    companionPriorityTarget_ = priorityTarget;
    companionFactoryHome_ = factoryHome;
    if (isCompanion_) {
        activeTimer_ = std::max(activeTimer_, 2.0f);
    }
}

bool AIRobot::hasReachedFactoryHome() const {
    if (!isCompanion_ || companionMode_ != AllyCommandMode::ReturningToFactory) {
        return false;
    }
    const float dx = position.x - companionFactoryHome_.x;
    const float dz = position.z - companionFactoryHome_.z;
    return (dx * dx + dz * dz <= 14.5f * 14.5f) && (position.y < -15.0f);
}

void AIRobot::setJumpJetsInstalled(bool installed) {
    jumpJetsInstalled_ = installed;
    if (!installed) {
        jumpjetFuel_ = 0.0f;
        jumpjetActive_ = false;
    } else if (jumpjetFuel_ <= 0.0f) {
        jumpjetFuel_ = maxJumpjetFuel_;
    }
}

void AIRobot::applyTieredLoadout(const RobotPartTiers& tiers) {
    partTiers_ = tiers;
    const RobotBuild& base = buildForClass(build().robotClass);
    const auto weapMultFor = [](int tier) {
        return (tier >= 2) ? RobotPartTiers::kTier2StatMult : 1.0f;
    };
    const auto partMultFor = [](int tier) {
        return (tier >= 2) ? RobotPartTiers::kTier2PartStatMult : 1.0f;
    };

    const auto setPartMax = [&](RobotPart p, float newMax) {
        PartVitals& pv = parts[static_cast<int>(p)];
        if (pv.destroyed) {
            pv.max = newMax;
            return;
        }
        const float ratio = (pv.max > 1e-4f) ? std::clamp(pv.health / pv.max, 0.0f, 1.0f) : 1.0f;
        pv.max = newMax;
        pv.health = newMax * ratio;
    };

    setPartMax(RobotPart::Head, base.headHealth * partMultFor(tiers.head));
    setPartMax(RobotPart::Torso, base.torsoHealth * partMultFor(tiers.torso));
    setPartMax(RobotPart::ArmL, base.armHealth * partMultFor(tiers.armL));
    setPartMax(RobotPart::ArmR, base.armHealth * partMultFor(tiers.armR));
    setPartMax(RobotPart::LegL, base.legHealth * partMultFor(tiers.legL));
    setPartMax(RobotPart::LegR, base.legHealth * partMultFor(tiers.legR));

    maxHealth = parts[static_cast<int>(RobotPart::Torso)].max;
    if (!parts[static_cast<int>(RobotPart::Torso)].destroyed &&
        !parts[static_cast<int>(RobotPart::Head)].destroyed) {
        health = parts[static_cast<int>(RobotPart::Torso)].health;
    }

    const float shieldRatio =
        (maxShield > 1e-4f) ? std::clamp(shield / maxShield, 0.0f, 1.0f) : 1.0f;
    maxShield = base.shield * partMultFor(tiers.torso);
    shield = maxShield * shieldRatio;

    const float energyRatio =
        (maxEnergy > 1e-4f) ? std::clamp(energy / maxEnergy, 0.0f, 1.0f) : 1.0f;
    maxEnergy = base.maxEnergy * partMultFor(tiers.reactor);
    energy = maxEnergy * energyRatio;
    energyRegenRate = base.energyRegen * partMultFor(tiers.reactor);

    // Legs: +15% movement speed per Tier 2 leg (+30% with both legs Tier 2).
    const int t2Legs = (tiers.legL >= 2 ? 1 : 0) + (tiers.legR >= 2 ? 1 : 0);
    legTierSpeedScale_ = 1.0f + 0.15f * static_cast<float>(t2Legs);

    // Jump Jets: +30% fuel capacity and +30% vertical thrust.
    const float jetMult = partMultFor(tiers.jumpJets);
    maxJumpjetFuel_ = base.maxJumpjetFuel * jetMult;
    jumpjetThrustScale_ = jetMult;
    if (jumpJetsInstalled_) {
        jumpjetFuel_ = maxJumpjetFuel_;
    }

    // Dash Unit: +30% speed, +30% distance, -30% energy cost.
    if (base.robotClass == RobotClass::Titan) {
        dashPart_ = dashPartSpecNone();
    } else if (base.robotClass == RobotClass::ScoutSR1) {
        dashPart_ = (tiers.dash >= 2) ? dashPartSpecSR1T2() : dashPartSpecSR1();
    } else if (base.robotClass == RobotClass::MediumMR1) {
        dashPart_ = (tiers.dash >= 2) ? dashPartSpecMR1T2() : dashPartSpecMR1();
    } else if (base.robotClass == RobotClass::MediumMR3) {
        dashPart_ = (tiers.dash >= 2) ? dashPartSpecMR3T2() : dashPartSpecMR3();
    } else if (base.robotClass == RobotClass::SmallSR3) {
        dashPart_ = (tiers.dash >= 2) ? dashPartSpecSR3T2() : dashPartSpecSR3();
    } else {
        dashPart_ = (tiers.dash >= 2) ? dashPartSpecSR2T2() : dashPartSpecSR2();
    }

    // Hand Weapons: +20% damage, +20% range, -20% laser energy cost.
    const float weapMult = weapMultFor(tiers.handWeapon);
    const bool rifle = base.weaponLoadout == WeaponLoadout::TwoHandedRifle;
    const bool rightPistol =
        base.weaponLoadout == WeaponLoadout::DualPistols ||
        base.weaponLoadout == WeaponLoadout::TwoHandedPistol;
    const bool leftPistol = base.weaponLoadout == WeaponLoadout::DualPistols;
    if (rifle || rightPistol || leftPistol) {
        rig.setEquippedHandWeapons(rightPistol, leftPistol, rifle,
                                   base.weaponRange * weapMult,
                                   base.weaponDamage * weapMult);
    }
    handWeaponEnergyCost_ =
        (tiers.handWeapon >= 2) ? (kLaserCostPerBolt * RobotPartTiers::kTier2CostMult) : -1.0f;
}

void AIRobot::setReactorSeekTarget(std::optional<Vector3> target) {
    if (allowReactorCharge_ && target.has_value()) {
        reactorSeekActive_ = true;
        reactorSeekPos_ = *target;
        activeTimer_ = std::max(activeTimer_, 1.5f);
    } else {
        reactorSeekActive_ = false;
    }
}

void AIRobot::setSearchAnchor(const Vector3& position) {
    tactics_.setSearchAnchor(position);
}

void AIRobot::onFire(std::function<void(const LaserShot&)> callback) {
    if (callback) fireCallbacks_.push_back(std::move(callback));
}

void AIRobot::onFireRocket(
    std::function<void(const Vector3& origin, const Vector3& dir)> callback) {
    if (callback) rocketCallbacks_.push_back(std::move(callback));
}

void AIRobot::onFireArtillery(
    std::function<void(const Vector3& origin, const Vector3& launchVelocity)> callback) {
    if (callback) artilleryCallbacks_.push_back(std::move(callback));
}

void AIRobot::onFireShoulderTurret(std::function<void(const LaserShot&)> callback) {
    if (callback) shoulderTurretCallbacks_.push_back(std::move(callback));
}

void AIRobot::onFireMissile(std::function<void(const MissileLaunchEvent&)> callback) {
    if (callback) missileCallbacks_.push_back(std::move(callback));
}

void AIRobot::onFootstep(std::function<void(const Vector3& footPos)> callback) {
    if (callback) footstepCallbacks_.push_back(std::move(callback));
}

void AIRobot::notifyHostileShot(const Vector3& shotPosition, int sourceTeam) {
    // Gunfire is audible across the player detection distance (kPlayerDetectionRange).
    if (sourceTeam == teamId) return;
    const float hearRange = (sourceTeam == kPlayerTeam) ? kPlayerDetectionRange : kSensorRange;
    const float dx = shotPosition.x - position.x;
    const float dy = shotPosition.y - position.y;
    const float dz = shotPosition.z - position.z;
    if (dx * dx + dy * dy + dz * dz <= hearRange * hearRange) {
        tactics_.noteHostileShot(shotPosition);
    }
}

void AIRobot::notifyAttackedBy(const Damageable* attacker, const Vector3& attackerPos) {
    if (attacker == nullptr || health <= 0.0f) return;
    // Immediately promote to Active and trigger a next-frame tactical re-think
    // so even distant/dormant robots counter-attack the instant they are fired upon.
    lod_ = AiLod::Active;
    activeTimer_ = std::max(activeTimer_, 12.0f);
    thinkAccumulator_ = kAiThinkInterval;
    tactics_.noteAttackedBy(attacker, attackerPos);
}

namespace {
/** Think interval (seconds) for a spatial tier. */
float thinkIntervalFor(AiLod lod) {
    switch (lod) {
        case AiLod::Coarse: return kAiThinkInterval * kLodCoarseThinkScale;
        case AiLod::Dormant: return kAiThinkInterval * kLodDormantThinkScale;
        case AiLod::Active: break;
    }
    return kAiThinkInterval;
}
}  // namespace

void AIRobot::updateLod(const std::vector<AiTargetSnapshot>& targets, float dt) {
    activeTimer_ = std::max(0.0f, activeTimer_ - dt);
    const AiTargetSnapshot* playerTarget = nullptr;
    for (const AiTargetSnapshot& candidate : targets) {
        if (candidate.isPlayer && !candidate.dead) {
            playerTarget = &candidate;
            break;
        }
    }
    if (playerTarget == nullptr) {
        lod_ = AiLod::Active;  // no player in this mode: run the full sim
        return;
    }
    const float dx = position.x - playerTarget->position.x;
    const float dz = position.z - playerTarget->position.z;
    const float distance = std::sqrt(dx * dx + dz * dz);
    const float activeDist =
        build().robotClass == RobotClass::Titan ? 520.0f : kLodActiveDistance;
    AiLod next = AiLod::Dormant;
    if (activeTimer_ > 0.0f || distance < activeDist) {
        next = AiLod::Active;
    } else if (distance < kLodCoarseDistance) {
        next = AiLod::Coarse;
    }
    if (next != lod_) {
        lod_ = next;
        // Re-seed the accumulator from the normalized spawn phase so robots
        // stay staggered under the new (longer) think interval instead of
        // re-synchronizing on one frame.
        thinkAccumulator_ = thinkPhase_ * thinkIntervalFor(lod_);
    }
}

void AIRobot::update(float dt, const std::vector<AiTargetSnapshot>& targets) {
    if (dt <= 0.0f) return;
    if (panicTimer_ > 0.0f) {
        panicTimer_ = std::max(0.0f, panicTimer_ - dt);
        if (panicTimer_ <= 0.0f) {
            // Force immediate re-think on panic exit so the robot stands back up right away.
            thinkAccumulator_ = kAiThinkInterval * 2.0f;
        }
    }
    updateLod(targets, dt);
    const float thinkInterval =
        thinkIntervalFor(lod_) * (lod_ == AiLod::Active ? crowdThinkScale_ : 1.0f);
    thinkAccumulator_ += dt;
    // Skip tactics_.update() for living companions — the companion AI block below
    // owns 100% of their intent and previously threw away cachedIntent_!
    if (!(isCompanion_ && health > 0.0f) &&
        ((!phaseScheduled_ && !hasThinkIntent_) ||
         thinkAccumulator_ >= thinkInterval)) {
        const float thinkDt = hasThinkIntent_ ? thinkAccumulator_ : dt;
        // Carry the remainder instead of zeroing: the spawn-time think phase
        // stays staggered even when the tier changes the think interval.
        thinkAccumulator_ -= thinkInterval;
        if (thinkAccumulator_ < 0.0f) thinkAccumulator_ = 0.0f;
        const AiSelfSnapshot self{
            position, yaw, health, maxHealth, shield, maxShield, speedScale(), teamId,
            this, grounded_, dashing_, position.y > 0.5f, canDash() ? dashFuel_ : 0.0f, jumpjetFuel_,
            build().radius, build().weaponRange, build().robotClass,
            (build().shoulderRocketRight || build().shoulderRocketLeft) &&
                rocketCooldownTimer_ <= 0.0f,
            build().shoulderArtillery && artilleryCooldownTimer_ <= 0.0f,
            isPanicking(),
        };
        cachedIntent_ = tactics_.update(thinkDt, self, targets, lod_);
        hasThinkIntent_ = true;
        // Any combat state (or an actual volley) means the robot is in the
        // fight: hold Active for a while regardless of distance.
        if (cachedIntent_.state != AiState::Search) activeTimer_ = kLodCombatMemory;
    }

    // Companion AI override (player-assembled SR2 from the Basement Ally Factory):
    // handles Follow (wingman + player target priority), Sentry (hold position &
    // fire at any enemy in range), and ReturningToFactory (walk home to dock).
    if (isCompanion_ && health > 0.0f) {
        activeTimer_ = std::max(activeTimer_, 2.0f);
        companionFireCooldown_ = std::max(0.0f, companionFireCooldown_ - dt);
        companionRepathTimer_ = std::max(0.0f, companionRepathTimer_ - dt);
        companionTargetScanTimer_ -= dt;

        const Vector3 eyePos = rig.eyeWorld();
        const float engageRange = build().shoulderArtillery
                                      ? 500.0f
                                      : std::max(build().weaponRange, 200.0f);
        const auto pickTargetAim = [&](const AiTargetSnapshot& t) -> Vector3 {
            static constexpr RobotPart kOrder[6] = {
                RobotPart::Torso, RobotPart::Head, RobotPart::ArmL,
                RobotPart::ArmR,  RobotPart::LegL, RobotPart::LegR,
            };
            for (RobotPart p : kOrder) {
                if (!t.partDestroyed[static_cast<int>(p)] && t.hasPartCenters) {
                    return t.partCenters[static_cast<int>(p)];
                }
            }
            return Vector3Add(t.position, Vector3{0.0f, t.torsoHeight, 0.0f});
        };

        const AiTargetSnapshot* chosenTarget = nullptr;
        if (companionMode_ == AllyCommandMode::Follow ||
            companionMode_ == AllyCommandMode::Sentry) {
            // Re-scan LOS at 10 Hz (or immediately if cached target died/out-of-range);
            // check priority target & distance BEFORE calling expensive 3D lineOfSight!
            if (companionTargetScanTimer_ > 0.0f && companionCachedTarget_ != nullptr) {
                for (const AiTargetSnapshot& cand : targets) {
                    if (cand.entity == companionCachedTarget_ && !cand.dead &&
                        cand.teamId != teamId) {
                        const Vector3 chest = pickTargetAim(cand);
                        if (Vector3Distance(eyePos, chest) <= engageRange) {
                            chosenTarget = &cand;
                        }
                        break;
                    }
                }
            }
            if (chosenTarget == nullptr || companionTargetScanTimer_ <= 0.0f) {
                companionTargetScanTimer_ = 0.10f;
                chosenTarget = nullptr;
                float bestDist = engageRange + 1.0f;
                // Test player's priority target first.
                if (companionPriorityTarget_ != nullptr) {
                    for (const AiTargetSnapshot& cand : targets) {
                        if (cand.entity == companionPriorityTarget_ && !cand.dead &&
                            cand.teamId != teamId) {
                            const Vector3 chest = pickTargetAim(cand);
                            if (Vector3Distance(eyePos, chest) <= engageRange &&
                                (tacticalMap_ == nullptr ||
                                 tacticalMap_->lineOfSight(eyePos, chest))) {
                                chosenTarget = &cand;
                            }
                            break;
                        }
                    }
                }
                if (chosenTarget == nullptr) {
                    for (const AiTargetSnapshot& cand : targets) {
                        if (cand.entity == nullptr || cand.dead || cand.teamId == teamId) continue;
                        const Vector3 chest = pickTargetAim(cand);
                        const float dist = Vector3Distance(eyePos, chest);
                        if (dist > engageRange || dist >= bestDist) continue;
                        if (tacticalMap_ != nullptr &&
                            !tacticalMap_->lineOfSight(eyePos, chest)) {
                            continue;
                        }
                        bestDist = dist;
                        chosenTarget = &cand;
                    }
                }
                companionCachedTarget_ = chosenTarget != nullptr ? chosenTarget->entity : nullptr;
            }
        } else {
            companionCachedTarget_ = nullptr;
        }

        const auto steerTowardPoint = [&](const Vector3& dest, bool useNav) -> Vector3 {
            Vector3 steer = dest;
            if (useNav && tacticalMap_ != nullptr && tacticalMap_->ready() &&
                position.y >= -6.0f && dest.y >= -6.0f) {
                const bool staleGoal =
                    !companionNavPath_.empty() &&
                    Vector3Distance(companionNavPath_.back(), dest) > 10.0f;
                if (companionRepathTimer_ <= 0.0f || companionNavPath_.empty() || staleGoal) {
                    companionRepathTimer_ = 0.85f;
                    companionNavPath_.clear();
                    companionNavIdx_ = 0;
                    const Vector3 snapped =
                        tacticalMap_->snapToWalkable(dest).value_or(dest);
                    tacticalMap_->findPath(position, snapped, companionNavPath_);
                }
                while (companionNavIdx_ < companionNavPath_.size()) {
                    const Vector3& wp = companionNavPath_[companionNavIdx_];
                    const float wdx = wp.x - position.x;
                    const float wdz = wp.z - position.z;
                    if (wdx * wdx + wdz * wdz <= 3.5f * 3.5f) {
                        ++companionNavIdx_;
                    } else {
                        steer = wp;
                        break;
                    }
                }
            }
            Vector3 d{steer.x - position.x, 0.0f, steer.z - position.z};
            const float len = Vector3Length(d);
            return (len > 1e-4f) ? Vector3Scale(d, 1.0f / len) : Vector3{};
        };

        AiIntent compIntent{};
        compIntent.state = (chosenTarget != nullptr) ? AiState::Engage : AiState::Search;
        compIntent.crouch = false;
        compIntent.dash = false;
        compIntent.jump = false;
        compIntent.jetting = false;

        if (companionMode_ == AllyCommandMode::Sentry) {
            // SENTRY MODE: stay anchored at current position; track & shoot hostiles in range.
            compIntent.moveDir = Vector3{};
            if (chosenTarget != nullptr) {
                compIntent.aimPoint = pickTargetAim(*chosenTarget);
                compIntent.armRaise = 1.0f;
                const float dTarget = Vector3Distance(position, chosenTarget->position);
                if (companionFireCooldown_ <= 0.0f && dTarget <= build().weaponRange) {
                    compIntent.fire = true;
                    companionFireCooldown_ =
                        (build().weaponLoadout == WeaponLoadout::DualGatlings) ? 0.0f : 0.26f;
                }
                if (dTarget >= 16.0f && dTarget <= 200.0f && rocketCooldownTimer_ <= 0.0f &&
                    (build().shoulderRocketRight || build().shoulderRocketLeft)) {
                    compIntent.fireRocket = true;
                }
                if (build().shoulderArtillery && artilleryCooldownTimer_ <= 0.0f &&
                    dTarget >= 28.0f && dTarget <= 500.0f) {
                    compIntent.fireArtillery = true;
                    compIntent.artilleryTarget = chosenTarget->position;
                }
            } else {
                const float sweep = yaw + 0.32f * dt;
                compIntent.aimPoint = Vector3Add(
                    position, Vector3{std::sin(sweep) * 20.0f, build().shoulderY,
                                      std::cos(sweep) * 20.0f});
                compIntent.armRaise = 0.0f;
            }
        } else if (companionMode_ == AllyCommandMode::ReturningToFactory) {
            // RETURN TO FACTORY: navigate cleanly down South Basement Ramp -> East Archway -> Cradle.
            Vector3 goal = companionFactoryHome_;
            bool useSurfaceNav = false;
            const bool underground = position.y < -6.0f;
            if (!underground) {
                const Vector3 rampTop{0.0f, 0.0f, -172.0f};
                if (std::fabs(position.x) > 8.0f || position.z > -162.0f) {
                    goal = rampTop;
                    useSurfaceNav = true;
                } else {
                    goal = Vector3{0.0f, -24.0f, -98.0f};
                }
            } else if (position.x < 96.0f) {
                const float allyDoorZ = companionFactoryHome_.z;
                if (position.z < allyDoorZ - 36.0f && std::fabs(position.x) > 12.0f) {
                    goal = Vector3{0.0f, -24.0f, position.z + 24.0f};
                } else if (position.z < allyDoorZ - 24.0f) {
                    goal = Vector3{0.0f, -24.0f, allyDoorZ - 20.0f};
                } else {
                    goal = Vector3{98.0f, -24.0f, allyDoorZ};
                }
            }
            compIntent.moveDir = steerTowardPoint(goal, useSurfaceNav);
            const Vector3 lookDir =
                Vector3LengthSqr(compIntent.moveDir) > 1e-4f
                    ? compIntent.moveDir
                    : Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
            compIntent.aimPoint = Vector3Add(
                position, Vector3{lookDir.x * 24.0f, build().shoulderY, lookDir.z * 24.0f});
            compIntent.armRaise = 0.0f;
        } else {
            // FOLLOW MODE: follow player (or formation slot) while attacking targets in range.
            const bool allyUnderground = position.y < -6.0f;
            const bool playerUnderground = companionFollowPos_.y < -6.0f;
            const float distToPlayer = Vector3Distance(position, companionFollowPos_);
            const bool needMove =
                (allyUnderground != playerUnderground) || (distToPlayer > companionArrivalRadius_);
            if (needMove) {
                Vector3 goal = companionFollowPos_;
                bool useSurfaceNav = false;
                if (allyUnderground && position.x > 98.0f &&
                    (!playerUnderground || companionFollowPos_.x <= 98.0f)) {
                    goal = Vector3{92.0f, -24.0f, companionFactoryHome_.z};  // exit East Ally Side Room archway
                } else if (allyUnderground && !playerUnderground) {
                    if (position.z > -94.0f && std::fabs(position.x) > 14.0f) {
                        goal = Vector3{0.0f, -24.0f, std::max(-94.0f, position.z - 20.0f)};
                    } else if (position.z > -96.0f) {
                        goal = Vector3{0.0f, -24.0f, -100.0f};
                    } else {
                        goal = Vector3{0.0f, 0.0f, -172.0f};
                    }
                } else if (!allyUnderground && playerUnderground) {
                    if (std::fabs(position.x) > 8.0f || position.z > -162.0f) {
                        goal = Vector3{0.0f, 0.0f, -172.0f};
                        useSurfaceNav = true;
                    } else {
                        goal = Vector3{0.0f, -24.0f, -98.0f};
                    }
                } else if (!allyUnderground && !playerUnderground && distToPlayer > 22.0f) {
                    useSurfaceNav = true;
                }
                compIntent.moveDir = steerTowardPoint(goal, useSurfaceNav);
            }

            // Friendly formation separation: keep squad wingmen from crowding
            // or clipping shoulders while marching or holding formation slots.
            Vector3 sep{};
            constexpr float kAllySepDist = 7.5f;
            for (const AiTargetSnapshot& cand : targets) {
                if (cand.entity == nullptr || cand.dead || cand.entity == this ||
                    cand.teamId != teamId) {
                    continue;
                }
                const float dx = position.x - cand.position.x;
                const float dz = position.z - cand.position.z;
                const float dSq = dx * dx + dz * dz;
                if (dSq > 1e-4f && dSq < kAllySepDist * kAllySepDist) {
                    const float d = std::sqrt(dSq);
                    const float push = (kAllySepDist - d) / kAllySepDist;
                    sep.x += (dx / d) * push;
                    sep.z += (dz / d) * push;
                }
            }
            const float sepLen = Vector3Length(sep);
            if (sepLen > 1e-3f) {
                if (needMove) {
                    compIntent.moveDir = Vector3Normalize(
                        Vector3Add(compIntent.moveDir, Vector3Scale(sep, 0.85f)));
                } else if (sepLen > 0.25f) {
                    compIntent.moveDir = Vector3Scale(sep, 1.0f / sepLen);
                }
            }

            if (chosenTarget != nullptr) {
                compIntent.aimPoint = pickTargetAim(*chosenTarget);
                compIntent.armRaise = 1.0f;
                const float dTarget = Vector3Distance(position, chosenTarget->position);
                if (companionFireCooldown_ <= 0.0f && dTarget <= build().weaponRange) {
                    compIntent.fire = true;
                    companionFireCooldown_ =
                        (build().weaponLoadout == WeaponLoadout::DualGatlings) ? 0.0f : 0.28f;
                }
                if (dTarget >= 16.0f && dTarget <= 200.0f && rocketCooldownTimer_ <= 0.0f &&
                    (build().shoulderRocketRight || build().shoulderRocketLeft)) {
                    compIntent.fireRocket = true;
                }
                if (build().shoulderArtillery && artilleryCooldownTimer_ <= 0.0f &&
                    dTarget >= 28.0f && dTarget <= 500.0f) {
                    compIntent.fireArtillery = true;
                    compIntent.artilleryTarget = chosenTarget->position;
                }
            } else if (Vector3LengthSqr(compIntent.moveDir) > 1e-4f) {
                compIntent.aimPoint = Vector3Add(
                    position, Vector3{compIntent.moveDir.x * 24.0f, build().shoulderY,
                                      compIntent.moveDir.z * 24.0f});
                compIntent.armRaise = 0.0f;
            } else {
                compIntent.aimPoint = Vector3Add(
                    position, Vector3{std::sin(yaw) * 20.0f, build().shoulderY,
                                      std::cos(yaw) * 20.0f});
                compIntent.armRaise = 0.0f;
            }
        }

        cachedIntent_ = compIntent;
        hasThinkIntent_ = true;
        // Nearby fallen glowing reactor: walk directly over the cracked torso and
    // crouch for 3.0 seconds to absorb the +30%/+60% weapon power charge!
    if (allowReactorCharge_ && reactorSeekActive_ && health > 0.0f &&
        !isPanicking() && !stationaryGuard_) {
        const float dx = reactorSeekPos_.x - position.x;
        const float dz = reactorSeekPos_.z - position.z;
        const float distXz = std::sqrt(dx * dx + dz * dz);
        const float crouchReach = std::max(2.6f, build().radius + 1.2f);
        if (distXz <= crouchReach) {
            cachedIntent_.moveDir = Vector3{};
            cachedIntent_.crouch = true;
            cachedIntent_.dash = false;
            cachedIntent_.jump = false;
            cachedIntent_.jetting = false;
        } else {
            cachedIntent_.moveDir = Vector3{dx / distXz, 0.0f, dz / distXz};
            cachedIntent_.crouch = false;
            cachedIntent_.dash = false;
        }
    }

    applyIntent(cachedIntent_, dt);
        if (build().shoulderTurret &&
            companionMode_ != AllyCommandMode::ReturningToFactory) {
            updateShoulderTurret(dt, targets);
        }
        if (rig.hasAnyShoulderMissile() &&
            companionMode_ != AllyCommandMode::ReturningToFactory) {
            updateShoulderMissiles(dt, targets);
        }
        cachedIntent_.fire = false;
        cachedIntent_.fireRocket = false;
        cachedIntent_.fireArtillery = false;
        cachedIntent_.dash = false;
        cachedIntent_.jump = false;
        return;
    }

    // Factory-built replacement march (and scripted basement breach march):
    // walk along waypoints; when scriptedBreachHold_ is active, hold fire and
    // march cleanly without yielding to combat until released.
    if (scriptedBreachHold_) {
        lod_ = AiLod::Active;
        activeTimer_ = std::max(activeTimer_, 2.0f);
        cachedIntent_.fire = false;
        cachedIntent_.fireRocket = false;
        cachedIntent_.fireArtillery = false;
        cachedIntent_.dash = false;
        cachedIntent_.jump = false;
        cachedIntent_.crouch = false;
    }
    if (marchIndex_ < marchWaypoints_.size() &&
        (scriptedBreachHold_ || !hasThinkIntent_ || cachedIntent_.state == AiState::Search)) {
        activeTimer_ = std::max(activeTimer_, 0.5f);
        const bool isFinalLeg = (marchIndex_ + 1 == marchWaypoints_.size());
        const Vector3& goal = marchWaypoints_[marchIndex_];
        const float dxGoal = goal.x - position.x;
        const float dzGoal = goal.z - position.z;
        const float goalDist = std::sqrt(dxGoal * dxGoal + dzGoal * dzGoal);
        const float arriveDist = scriptedBreachHold_ ? 3.0f : (isFinalLeg ? 9.0f : 5.0f);
        if (goalDist <= arriveDist) {
            ++marchIndex_;
            marchNavPath_.clear();
            marchNavIdx_ = 0;
            if (marchIndex_ >= marchWaypoints_.size()) {
                marchWaypoints_.clear();
                marchIndex_ = 0;
                setSearchAnchor(marchSearchCenter_);
                setSearchCenter(marchSearchCenter_);
                if (scriptedBreachHold_) {
                    cachedIntent_.moveDir = Vector3{};
                }
            }
        } else {
            Vector3 steerTarget = goal;
            // Skip surface TacticalMap A* when underground in the basement (y < -1).
            const bool undergroundLeg = (position.y < -1.0f || goal.y < -1.0f);
            if (!undergroundLeg && isFinalLeg && tacticalMap_ != nullptr && tacticalMap_->ready()) {
                marchRepathTimer_ -= dt;
                if (marchRepathTimer_ <= 0.0f || marchNavPath_.empty()) {
                    marchRepathTimer_ = 3.0f;
                    marchNavPath_.clear();
                    marchNavIdx_ = 0;
                    const Vector3 dest =
                        tacticalMap_->snapToWalkable(goal).value_or(goal);
                    tacticalMap_->findPath(position, dest, marchNavPath_);
                }
                while (marchNavIdx_ < marchNavPath_.size()) {
                    const Vector3& wp = marchNavPath_[marchNavIdx_];
                    const float wdx = wp.x - position.x;
                    const float wdz = wp.z - position.z;
                    if (wdx * wdx + wdz * wdz <= 3.5f * 3.5f) {
                        ++marchNavIdx_;
                    } else {
                        steerTarget = wp;
                        break;
                    }
                }
            }
            Vector3 dir{steerTarget.x - position.x, 0.0f, steerTarget.z - position.z};
            const float len = Vector3Length(dir);
            if (len > 1e-4f) {
                dir = Vector3Scale(dir, 1.0f / len);
                cachedIntent_.moveDir = dir;
                cachedIntent_.aimPoint = Vector3Add(
                    position, Vector3{dir.x * 24.0f, build().shoulderY, dir.z * 24.0f});
                cachedIntent_.armRaise = scriptedBreachHold_ ? 0.55f : 0.0f;
                cachedIntent_.crouch = false;
            }
        }
    } else if (scriptedBreachHold_) {
        cachedIntent_.moveDir = Vector3{};
        cachedIntent_.aimPoint = Vector3{
            marchSearchCenter_.x, marchSearchCenter_.y + build().shoulderY,
            marchSearchCenter_.z};
        cachedIntent_.armRaise = 0.85f;
    } else if (!patrolWaypoints_.empty() &&
               (!hasThinkIntent_ || cachedIntent_.state == AiState::Search)) {
        // Looping multi-floor interior patrol (East Weapons Factory buildings):
        // walks smoothly across floors & interior ramps until combat engages.
        const Vector3& goal = patrolWaypoints_[patrolIndex_ % patrolWaypoints_.size()];
        const float dxGoal = goal.x - position.x;
        const float dzGoal = goal.z - position.z;
        const float distXz = std::sqrt(dxGoal * dxGoal + dzGoal * dzGoal);
        const float dyGoal = std::fabs(goal.y - position.y);
        if (distXz <= 3.2f && dyGoal <= 4.0f) {
            patrolIndex_ = (patrolIndex_ + 1) % patrolWaypoints_.size();
        }
        const Vector3& activeGoal = patrolWaypoints_[patrolIndex_ % patrolWaypoints_.size()];
        Vector3 dir{activeGoal.x - position.x, 0.0f, activeGoal.z - position.z};
        const float len = Vector3Length(dir);
        if (len > 1e-4f) {
            dir = Vector3Scale(dir, 1.0f / len);
            cachedIntent_.moveDir = dir;
            cachedIntent_.aimPoint = Vector3Add(
                position, Vector3{dir.x * 22.0f, build().shoulderY, dir.z * 22.0f});
            cachedIntent_.armRaise = 0.0f;
            cachedIntent_.crouch = false;
        }
    }

    // Nearby fallen glowing reactor: walk directly over the cracked torso and
    // crouch for 3.0 seconds to absorb the +30%/+60% weapon power charge!
    if (allowReactorCharge_ && reactorSeekActive_ && health > 0.0f &&
        !isPanicking() && !stationaryGuard_) {
        const float dx = reactorSeekPos_.x - position.x;
        const float dz = reactorSeekPos_.z - position.z;
        const float distXz = std::sqrt(dx * dx + dz * dz);
        const float crouchReach = std::max(2.6f, build().radius + 1.2f);
        if (distXz <= crouchReach) {
            cachedIntent_.moveDir = Vector3{};
            cachedIntent_.crouch = true;
            cachedIntent_.dash = false;
            cachedIntent_.jump = false;
            cachedIntent_.jetting = false;
        } else {
            cachedIntent_.moveDir = Vector3{dx / distXz, 0.0f, dz / distXz};
            cachedIntent_.crouch = false;
            cachedIntent_.dash = false;
        }
    }

    // Stationary guard post: either marching once to its assigned firing post
    // (`stationaryGuardPostPos_`) or rooted permanently in place — never dashes,
    // jumps, or chases/follows targets, while freely aiming and firing at
    // hostiles within weapon range.
    if (stationaryGuard_) {
        cachedIntent_.moveDir = Vector3{};
        cachedIntent_.dash = false;
        cachedIntent_.jump = false;
        cachedIntent_.jetting = false;
        cachedIntent_.crouch = false;

        if (stationaryGuardMovingToPost_) {
            lod_ = AiLod::Active;
            activeTimer_ = std::max(activeTimer_, 2.0f);
            const float dxGoal = stationaryGuardPostPos_.x - position.x;
            const float dzGoal = stationaryGuardPostPos_.z - position.z;
            const float goalDist = std::sqrt(dxGoal * dxGoal + dzGoal * dzGoal);
            if (goalDist <= 3.2f) {
                stationaryGuardMovingToPost_ = false;
                marchNavPath_.clear();
                marchNavIdx_ = 0;
                setSearchAnchor(stationaryGuardPostPos_);
                setSearchCenter(stationaryGuardPostPos_);
            } else {
                Vector3 steerTarget = stationaryGuardPostPos_;
                if (tacticalMap_ != nullptr && tacticalMap_->ready()) {
                    marchRepathTimer_ -= dt;
                    if (marchRepathTimer_ <= 0.0f || marchNavPath_.empty()) {
                        marchRepathTimer_ = 2.0f;
                        marchNavPath_.clear();
                        marchNavIdx_ = 0;
                        const Vector3 dest =
                            tacticalMap_->snapToWalkable(stationaryGuardPostPos_)
                                .value_or(stationaryGuardPostPos_);
                        tacticalMap_->findPath(position, dest, marchNavPath_);
                    }
                    while (marchNavIdx_ < marchNavPath_.size()) {
                        const Vector3& wp = marchNavPath_[marchNavIdx_];
                        const float wdx = wp.x - position.x;
                        const float wdz = wp.z - position.z;
                        if (wdx * wdx + wdz * wdz <= 3.5f * 3.5f) {
                            ++marchNavIdx_;
                        } else {
                            steerTarget = wp;
                            break;
                        }
                    }
                }
                Vector3 dir{steerTarget.x - position.x, 0.0f, steerTarget.z - position.z};
                const float len = Vector3Length(dir);
                if (len > 1e-4f) {
                    dir = Vector3Scale(dir, 1.0f / len);
                    // Proactive Medium-chassis obstacle clearance steer: if straight ahead is
                    // blocked by a building corner or prop, blend a clean side-step around it.
                    if (arena_ != nullptr) {
                        const Vector3 probe = Vector3Add(position, Vector3Scale(dir, build().radius + 1.8f));
                        if (arena_->isBlockedXZ(probe, build().radius + 0.25f, build().topHeight)) {
                            const Vector3 leftPerp{-dir.z, 0.0f, dir.x};
                            const Vector3 rightPerp{dir.z, 0.0f, -dir.x};
                            const Vector3 pL = Vector3Add(position, Vector3Scale(leftPerp, build().radius + 2.2f));
                            const Vector3 pR = Vector3Add(position, Vector3Scale(rightPerp, build().radius + 2.2f));
                            const bool lFree = !arena_->isBlockedXZ(pL, build().radius + 0.2f, build().topHeight);
                            const bool rFree = !arena_->isBlockedXZ(pR, build().radius + 0.2f, build().topHeight);
                            if (lFree && !rFree) dir = Vector3Normalize(Vector3Add(dir, Vector3Scale(leftPerp, 1.6f)));
                            else if (rFree && !lFree) dir = Vector3Normalize(Vector3Add(dir, Vector3Scale(rightPerp, 1.6f)));
                            else dir = Vector3Normalize(Vector3Add(dir, Vector3Scale(leftPerp, 1.4f)));
                        }
                    }
                    cachedIntent_.moveDir = dir;
                    if (!hasThinkIntent_ || cachedIntent_.state == AiState::Search) {
                        cachedIntent_.aimPoint = Vector3Add(
                            position, Vector3{dir.x * 24.0f, build().shoulderY, dir.z * 24.0f});
                        cachedIntent_.armRaise = 0.35f;
                    }
                }
            }
        } else if (stationaryGuardHasFacePos_ &&
                   (!hasThinkIntent_ || cachedIntent_.state == AiState::Search)) {
            cachedIntent_.aimPoint = Vector3{
                stationaryGuardFacePos_.x, build().shoulderY, stationaryGuardFacePos_.z};
            cachedIntent_.armRaise = 0.55f;
        }

        // Keep active LOD when a hostile target is within laser range so the guard
        // locks on and fires immediately without waiting for coarse LOD ticks.
        const float maxRange = build().weaponRange;
        for (const AiTargetSnapshot& t : targets) {
            if (t.entity == this || t.entity == nullptr || t.health <= 0.0f) continue;
            if (t.teamId == teamId) continue;
            if (Vector3Distance(position, t.position) <= maxRange + 12.0f) {
                lod_ = AiLod::Active;
                activeTimer_ = std::max(activeTimer_, 1.5f);
                break;
            }
        }
    }

    applyIntent(cachedIntent_, dt);
    if (build().shoulderTurret) {
        updateShoulderTurret(dt, targets);
    }
    if (rig.hasAnyShoulderMissile()) {
        updateShoulderMissiles(dt, targets);
    }
    // These commands are edge/pulse intents. Movement, aim, jet sustain and
    // stance remain cached until the next tactical think.
    cachedIntent_.fire = false;
    cachedIntent_.fireRocket = false;
    cachedIntent_.fireArtillery = false;
    cachedIntent_.dash = false;
    cachedIntent_.jump = false;
}

void AIRobot::setThinkPhase(float phase) {
    // Normalized wait fraction in (0.01, 1]: 0 waits a full interval, 0.99
    // thinks almost immediately. Kept so tier changes can re-seed the
    // accumulator while preserving the per-robot stagger.
    thinkPhase_ = 1.0f - std::clamp(phase, 0.0f, 0.99f);
    thinkAccumulator_ = kAiThinkInterval * thinkPhase_;
    phaseScheduled_ = true;
}

void AIRobot::applyIntent(const AiIntent& intent, float dt) {
    Vector3 move = Vector3{intent.moveDir.x, 0.0f, intent.moveDir.z};
    const float moveLength = Vector3Length(move);
    if (moveLength > 1e-5f) move = Vector3Scale(move, 1.0f / moveLength);
    else move = Vector3{};

    // 0. Titan Artillery self-blast safety & firing-position repositioning:
    //    if firing artillery from the current spot would detonate inside the
    //    Titan's own splash danger zone (close target or nearby/overhead wall),
    //    hold fire and relocate to a clear firing position first!
    if (artilleryReposTimer_ > 0.0f) {
        artilleryReposTimer_ = std::max(0.0f, artilleryReposTimer_ - dt);
    }
    if (artilleryReposSearchTimer_ > 0.0f) {
        artilleryReposSearchTimer_ = std::max(0.0f, artilleryReposSearchTimer_ - dt);
    }
    if (build().shoulderArtillery && health > 0.0f) {
        if (intent.fireArtillery && artilleryCooldownTimer_ <= 0.0f) {
            if (!isArtilleryShotSafeFrom(position, intent.artilleryTarget, yaw)) {
                artilleryPendingTarget_ = intent.artilleryTarget;
                if (!artilleryReposActive_ || artilleryReposSearchTimer_ <= 0.0f) {
                    const auto safeSpot = findSafeArtilleryPosition(intent.artilleryTarget);
                    if (safeSpot.has_value()) {
                        artilleryReposTarget_ = *safeSpot;
                    } else {
                        // Fallback: back away laterally from the dangerous target/obstruction.
                        Vector3 away{position.x - intent.artilleryTarget.x, 0.0f,
                                     position.z - intent.artilleryTarget.z};
                        const float len = Vector3Length(away);
                        away = (len > 1e-4f) ? Vector3Scale(away, 1.0f / len)
                                             : Vector3{std::cos(yaw), 0.0f, -std::sin(yaw)};
                        artilleryReposTarget_ = Vector3Add(position, Vector3Scale(away, 26.0f));
                    }
                    artilleryReposActive_ = true;
                    artilleryReposTimer_ = 4.0f;
                    artilleryReposSearchTimer_ = 0.50f;
                }
            } else if (artilleryReposActive_) {
                artilleryReposActive_ = false;
            }
        }
        if (artilleryReposActive_) {
            if (artilleryCooldownTimer_ > 0.0f || artilleryReposTimer_ <= 0.0f) {
                artilleryReposActive_ = false;
            } else if (isArtilleryShotSafeFrom(position, artilleryPendingTarget_, yaw)) {
                artilleryReposActive_ = false;
                fireArtillery(artilleryPendingTarget_);
            } else {
                const Vector3 toSpot{artilleryReposTarget_.x - position.x, 0.0f,
                                     artilleryReposTarget_.z - position.z};
                const float distSpot = Vector3Length(toSpot);
                if (distSpot > 2.5f) {
                    move = Vector3Scale(toSpot, 1.0f / distSpot);
                } else {
                    artilleryReposSearchTimer_ = 0.0f;
                }
            }
        }
    }

    // 1. Dash ignition: governed by the robot's Dash Part (SR1 = Vector Dash,
    //    SR2/Medium/Large = SR2 Dash Drive, Titan = disabled). Robots whose
    //    legs are destroyed can still dash at half speed.
    if (intent.dash && !dashing_ && !isStumbling() && canDash() &&
        dashFuel_ + 1e-4f >= dashPart_.energyCost && moveLength > 1e-5f) {
        dashing_ = true;
        dashDistTraveled_ = 0.0f;
        dashDir_ = move;
        dashFuel_ = std::max(0.0f, dashFuel_ - dashPart_.energyCost);
    }

    // 2. Jump edge while grounded; jetting sustains (and ignites) airborne.
    if (intent.jump && !dashing_ && !isStumbling() && grounded_) {
        tryJump();
    }
    if (intent.jetting && !dashing_ && !grounded_) {
        tryActivateJumpjet();
    }
    if (jumpjetActive_ && !intent.jetting) {
        jumpjetActive_ = false;
    }

    // 3. Horizontal movement & realistic leg turning:
    //    - Active stumble (from a dash impact) pushes the robot in the impact
    //      direction while pitching/rolling the torso off-balance.
    //    - Active dash overrides walking and snaps pelvis quickly into dashDir.
    //    - Walking backwards relative to torso facing uses half forward speed
    //      with legs facing forward (reverse stride).
    //    - Walking forward/left/right rotates the legs at 180 deg / 1.5 s and
    //      holds translation until the legs have turned toward the travel heading.
    const Vector3 previous = position;
    const float prevX = position.x;
    const float prevZ = position.z;
    float intendedSpeed = 0.0f;
    float pelvisTurnStep = 0.0f;
    const bool stumblingNow = stumbleTimer_ > 0.0f;
    if (stumblingNow) {
        stumbleTimer_ = std::max(0.0f, stumbleTimer_ - dt);
        dashing_ = false;
        turningAround_ = false;
        position.x += stumbleVel_.x * dt;
        position.z += stumbleVel_.z * dt;
        const float damp = std::exp(-4.0f * dt);
        stumbleVel_.x *= damp;
        stumbleVel_.z *= damp;
        intendedSpeed = std::hypot(stumbleVel_.x, stumbleVel_.z);
        const float u = 1.0f - (stumbleTimer_ / std::max(0.05f, stumbleDuration_));
        const float env = std::sin(PI * std::pow(std::clamp(u, 0.0f, 1.0f), 0.65f));
        rig.stumblePitch = stumbleLocalPitch_ * env;
        rig.stumbleRoll = stumbleLocalRoll_ * env;
        if (stumbleTimer_ <= 0.0f) {
            stumbleVel_ = Vector3{};
            rig.stumblePitch = 0.0f;
            rig.stumbleRoll = 0.0f;
        }
    } else if (std::fabs(rig.stumblePitch) > 1e-4f || std::fabs(rig.stumbleRoll) > 1e-4f) {
        const float decay = std::exp(-14.0f * dt);
        rig.stumblePitch *= decay;
        rig.stumbleRoll *= decay;
    }

    if (stumblingNow) {
        // Voluntary locomotion suppressed while staggering from a dash impact.
    } else if (dashing_ && canDash()) {
        const float effDashSpeed = dashPart_.speedUnitsPerSec * dashSpeedScale();
        const float effMaxDist = dashPart_.maxDistanceUnits * dashSpeedScale();
        const float stepDist = std::min(effDashSpeed * dt,
                                        std::max(0.0f, effMaxDist - dashDistTraveled_));
        intendedSpeed = effDashSpeed;
        position.x += dashDir_.x * stepDist;
        position.z += dashDir_.z * stepDist;
        dashDistTraveled_ += stepDist;
        const float pelvisTarget = std::atan2(dashDir_.x, dashDir_.z);
        pelvisYaw_ += wrapAngle(pelvisTarget - pelvisYaw_) * (1.0f - std::exp(-kPelvisTurnRate * dt));
        pelvisYaw_ = wrapAngle(pelvisYaw_);
        turningAround_ = false;
    } else if (speedScale() > 0.0f && Vector3LengthSqr(move) > 1e-6f) {
        const float moveYaw = std::atan2(move.x, move.z);
        const float moveDotFwd = move.x * std::sin(yaw) + move.z * std::cos(yaw);
        const bool walkingBackward = (moveDotFwd < -0.35f);
        const float pelvisTarget = walkingBackward ? wrapAngle(moveYaw + PI) : moveYaw;

        const float prevPelvisYaw = pelvisYaw_;
        pelvisYaw_ = robotMove::stepPelvisYaw(pelvisYaw_, pelvisTarget, dt, &pelvisTurnStep);

        float speed = build().speed * legTierSpeedScale_ * speedScale();
        if (walkingBackward) speed *= robotMove::kBackwardWalkSpeedScale;
        if (crouching_) speed *= robotMove::kCrouchSpeedScale;
        if (grounded_) {
            speed *= robotMove::updateTurnaroundWalkScale(
                turningAround_, prevPelvisYaw, pelvisYaw_, pelvisTarget);
        } else {
            turningAround_ = false;
        }
        intendedSpeed = speed;
        position.x += move.x * intendedSpeed * dt;
        position.z += move.z * intendedSpeed * dt;
    } else {
        turningAround_ = false;
        pelvisYaw_ = robotMove::stepPelvisYaw(pelvisYaw_, yaw, dt, &pelvisTurnStep);
    }

    // 4. Ground-height gate: ramp sides and deck rails wall off moves that
    //    would need to climb more than kMaxStepUp (same as the player).
    if ((stumblingNow || dashing_ || Vector3LengthSqr(move) > 1e-6f) &&
        (highway_ != nullptr || arena_ != nullptr)) {
        const auto walled = [&](float x, float z) {
            bool blocked = false;
            if (highway_ != nullptr) {
                (void)highway_->groundHeight(Vector3{x, position.y, z}, position.y,
                                             robotMove::kMaxStepUp, &blocked);
                if (blocked) return true;
            }
            if (arena_ != nullptr) {
                (void)arena_->basementGroundHeight(Vector3{x, position.y, z}, position.y,
                                                   robotMove::kMaxStepUp, &blocked);
                if (blocked) return true;
            }
            return false;
        };
        if (walled(position.x, position.z)) {
            const float newX = position.x;
            const float newZ = position.z;
            if (!walled(newX, prevZ)) {
                position.z = prevZ;
            } else if (!walled(prevX, newZ)) {
                position.x = prevX;
            } else {
                position.x = prevX;
                position.z = prevZ;
            }
        }
    }

    if (dashing_) {
        const float effMaxDist = dashPart_.maxDistanceUnits * dashSpeedScale();
        if (!canDash() || dashDistTraveled_ >= effMaxDist - 1e-4f) {
            dashing_ = false;
            dashDistTraveled_ = 0.0f;
            // Refill resumes as soon as the dash ends proportional to fuel spent.
            const float maxDash = std::max(0.01f, build().maxDashFuel);
            dashRegenTimer_ =
                ((maxDash - dashFuel_) / maxDash) * robotMove::kDashCooldown;
        }
    }

    aimTarget_ = intent.aimPoint;
    const Vector3 aimFlat = Vector3{aimTarget_.x - position.x, 0.0f, aimTarget_.z - position.z};
    if (Vector3LengthSqr(aimFlat) > 1e-6f) {
        const float desiredYaw = std::atan2(aimFlat.x, aimFlat.z);
        // Weighty class-scaled torso rotation speed: arms track the exact 3D
        // target independently ahead of the torso within realistic shoulder ROM!
        float torsoTurnRate = 5.5f;
        switch (build().robotClass) {
            case RobotClass::ScoutSR1:  torsoTurnRate = 6.8f; break;
            case RobotClass::Standard:  torsoTurnRate = 5.5f; break;
            case RobotClass::SmallSR3:  torsoTurnRate = 4.5f; break;
            case RobotClass::MediumMR1: torsoTurnRate = 5.2f; break;
            case RobotClass::Heavy:     torsoTurnRate = 4.0f; break;
            case RobotClass::MediumMR3: torsoTurnRate = 3.3f; break;
            case RobotClass::Large:    torsoTurnRate = 2.6f; break;
            case RobotClass::Titan:    torsoTurnRate = 1.9f; break;
        }
        yaw += wrapAngle(desiredYaw - yaw) * (1.0f - std::exp(-torsoTurnRate * dt));
        yaw = wrapAngle(yaw);
    }

    // 5. Fuel + vertical physics + horizontal collision. Walking into a
    //    standing building piece grinds it; dashing obliterates it.
    //    Stationary grounded Dormant bots far away skip redundant floor/arena checks.
    updateJumpjetFuel(dt);
    updateDashFuel(dt);
    const bool stationaryDormant =
        lod_ == AiLod::Dormant && grounded_ && !dashing_ && !stumblingNow && intendedSpeed <= 0.0f;
    if (!stationaryDormant) {
        updateVerticalMotion(dt);
        if (arena_) {
            arena_->shatterFragileAt(position, build().radius, build().topHeight,
                                     damageSystem_);
            const bool isTitan = build().robotClass == RobotClass::Titan;
            const bool isLarge = build().robotClass == RobotClass::Large || isTitan;
            if (isLarge && intendedSpeed > 0.0f) {
                // Large Siege Titans instantly smash through every standing
                // building piece their body contacts as they march forward;
                // colossal Titan-class robots immediately collapse the entire
                // building straight away as they walk into it!
                const float crushR = build().radius + 1.15f;
                const float yBot = position.y + 0.1f;
                const float yTop = position.y + build().topHeight;
                crushScratch_.clear();
                for (BuildingPiece* piece : arena_->piecesInRadius(position, crushR)) {
                    if (piece == nullptr || piece->health <= 0.0f ||
                        piece->state != PieceState::Standing) {
                        continue;
                    }
                    const float pBot = piece->center.y - piece->half.y;
                    const float pTop = piece->center.y + piece->half.y;
                    if (pTop <= yBot || pBot >= yTop) continue;
                    const float dx = position.x - piece->center.x;
                    const float dz = position.z - piece->center.z;
                    const float span = std::max(piece->half.x, piece->half.z) + crushR;
                    if (dx * dx + dz * dz <= span * span) {
                        crushScratch_.push_back(piece);
                    }
                }
                for (BuildingPiece* piece : crushScratch_) {
                    if (isTitan && collapseSystem_ != nullptr) {
                        collapseSystem_->collapseBuildingForPiece(piece);
                    }
                    if (piece->health > 0.0f) {
                        damageSystem_.applyDamage(*piece, 1.0e6f, position);
                    }
                }
            }
            if (BuildingPiece* contacted = arena_->collide(position, build().radius,
                                                           build().topHeight);
                contacted != nullptr && intendedSpeed > 0.0f) {
                if (isTitan && collapseSystem_ != nullptr) {
                    collapseSystem_->collapseBuildingForPiece(contacted);
                }
                if (dashing_ || isLarge) {
                    damageSystem_.applyDamage(*contacted, 1.0e6f, position);
                } else if (tactics_.debug().state != AiState::Search &&
                           patrolWaypoints_.empty()) {
                    // Only apply walk-ram chip damage in active combat, not while
                    // wandering/patrolling past highway pillars, props, and walls.
                    damageSystem_.applyDamage(*contacted,
                                              intendedSpeed * kRamDamagePerSpeedSecond * dt,
                                              position);
                }
            }
        }
    }

    // 6. Sync the rig and animate: dash lunge / crouch / air poses layer on
    //    top of the walk cycle exactly like the player rig. Dormant robots
    //    skip the pose work entirely — they render as simple boxes at that
    //    distance, so the animation is invisible anyway.
    crouching_ = intent.crouch && grounded_ && !dashing_;
    rig.position = position;
    rig.yaw = yaw;
    rig.pelvisYaw = pelvisYaw_;
    if (lod_ != AiLod::Dormant) {
        rig.setJumpAirborne(!grounded_);
        rig.setJumpjetActive(jumpjetActive_);
        rig.setCrouched(crouching_);
        rig.setDashing(dashing_);
        rig.updateJumpAnimation(dt);

        // Shoulder-aim pose while firing windows are open (raise blend, as if
        // the AI were holding Shift); arms independently aim directly at aimTarget_
        // regardless of current torso yaw, clamped to realistic shoulder ROM.
        const float raiseTarget = intent.armRaise;
        raiseBlend_ += (raiseTarget - raiseBlend_) * (1.0f - std::exp(-kRaiseBlendRate * dt));
        rig.aimArmsAt(aimTarget_, raiseBlend_);

        const float actualDx = position.x - previous.x;
        const float actualDz = position.z - previous.z;
        const float distXZ = std::sqrt(actualDx * actualDx + actualDz * actualDz);
        if (!dashing_ && grounded_ && distXZ > kWalkMoveEpsilon) {
            const float actDirX = actualDx / distXZ;
            const float actDirZ = actualDz / distXZ;
            const float sinP = std::sin(rig.pelvisYaw);
            const float cosP = std::cos(rig.pelvisYaw);
            const float forwardWeight = actDirX * sinP + actDirZ * cosP;
            const float strafeWeight = -actDirX * cosP + actDirZ * sinP;
            const float actualSpeed = distXZ / dt;
            const float refStanceSpeed =
                build().speed * (crouching_ ? robotMove::kCrouchSpeedScale : 1.0f);
            const float strideScale =
                RobotRig::walkStrideScale(actualSpeed, refStanceSpeed);
            const float prevPhase = walkPhase_;
            walkPhase_ += rig.walkPhaseDelta(distXZ, raiseBlend_, forwardWeight,
                                             strafeWeight, strideScale);
            const int prevStep = static_cast<int>(std::floor((prevPhase + PI * 0.5f) / PI));
            const int currStep = static_cast<int>(std::floor((walkPhase_ + PI * 0.5f) / PI));
            if (currStep > prevStep && !footstepCallbacks_.empty()) {
                const Vector3 footPos = rig.footWorld((currStep & 1) != 0);
                for (auto& cb : footstepCallbacks_) cb(footPos);
            }
            if (walkPhase_ > 2.0f * PI * 1000.0f) {
                walkPhase_ = std::fmod(walkPhase_, 2.0f * PI);
            }
            rig.poseWalk(walkPhase_, dt, raiseBlend_, forwardWeight, strafeWeight,
                         strideScale);
        } else if (!dashing_ && grounded_ && std::fabs(pelvisTurnStep) > 1e-4f) {
            const float prevPhase = walkPhase_;
            walkPhase_ += std::fabs(pelvisTurnStep) * 3.0f;
            const int prevStep = static_cast<int>(std::floor((prevPhase + PI * 0.5f) / PI));
            const int currStep = static_cast<int>(std::floor((walkPhase_ + PI * 0.5f) / PI));
            if (currStep > prevStep && !footstepCallbacks_.empty()) {
                const Vector3 footPos = rig.footWorld((currStep & 1) != 0);
                for (auto& cb : footstepCallbacks_) cb(footPos);
            }
            if (walkPhase_ > 2.0f * PI * 1000.0f) {
                walkPhase_ = std::fmod(walkPhase_, 2.0f * PI);
            }
            rig.poseWalk(walkPhase_, dt, raiseBlend_, 0.35f,
                         pelvisTurnStep >= 0.0f ? 0.90f : -0.90f, 0.92f);
            rig.swaggerRoll *= 1.45f;
            rig.swaggerSway *= 1.45f;
            rig.swaggerBob *= 1.45f;
        } else {
            rig.settleWalk(dt);
        }
        rig.poseJump();
    }

    if (rig.flashTimer > 0.0f) rig.flashTimer = std::max(0.0f, rig.flashTimer - dt);
    if (rig.shieldFlashTimer > 0.0f) {
        rig.shieldFlashTimer = std::max(0.0f, rig.shieldFlashTimer - dt);
    }

    if (rocketCooldownTimer_ > 0.0f) {
        rocketCooldownTimer_ = std::max(0.0f, rocketCooldownTimer_ - dt);
        rig.shoulderRocketLoaded = (rocketCooldownTimer_ <= 0.0f);
    }
    if (artilleryCooldownTimer_ > 0.0f) {
        artilleryCooldownTimer_ = std::max(0.0f, artilleryCooldownTimer_ - dt);
    }
    if (build().shoulderArtillery) {
        rig.artilleryPitch += (artilleryTargetPitch_ - rig.artilleryPitch) *
                              (1.0f - std::exp(-5.0f * dt));
    }

    // Titan dual rotary gatling guns: fire continuously at 100 shots/second
    // across a 300-unit radius while spinning both 6-barrel assemblies.
    if (build().weaponLoadout == WeaponLoadout::DualGatlings) {
        if (intent.fire && health > 0.0f) {
            gatlingBurstHold_ = 0.22f;
        }
        if (gatlingBurstHold_ > 0.0f && health > 0.0f) {
            gatlingBurstHold_ = std::max(0.0f, gatlingBurstHold_ - dt);
            rig.gatlingSpinAngle += dt * 32.0f;
            if (rig.gatlingSpinAngle > PI * 200.0f) {
                rig.gatlingSpinAngle = std::fmod(rig.gatlingSpinAngle, PI * 2.0f);
            }
            const bool leftAlive = !parts[static_cast<int>(RobotPart::ArmL)].destroyed;
            const bool rightAlive = !parts[static_cast<int>(RobotPart::ArmR)].destroyed;
            const float rateScale = (leftAlive && rightAlive) ? 1.0f
                                    : ((leftAlive || rightAlive) ? 0.5f : 0.0f);
            if (rateScale > 0.0f) {
                gatlingFireAccum_ += dt * kGatlingShotsPerSec * rateScale;
                int firedThisFrame = 0;
                while (gatlingFireAccum_ >= 1.0f && firedThisFrame < 8) {
                    gatlingFireAccum_ -= 1.0f;
                    fireSingleGatlingBolt();
                    ++firedThisFrame;
                }
            }
        } else {
            gatlingFireAccum_ = 0.0f;
        }
    } else if (intent.fire && health > 0.0f) {
        fire();
    }

    if (intent.fireRocket && health > 0.0f && rocketCooldownTimer_ <= 0.0f &&
        (build().shoulderRocketRight || build().shoulderRocketLeft)) {
        fireShoulderRocket();
    }
    if (intent.fireArtillery && health > 0.0f && artilleryCooldownTimer_ <= 0.0f &&
        build().shoulderArtillery && !artilleryReposActive_ &&
        isArtilleryShotSafeFrom(position, intent.artilleryTarget, yaw)) {
        fireArtillery(intent.artilleryTarget);
    }
}

bool AIRobot::isArtilleryShotSafeFrom(const Vector3& bodyPos,
                                      const Vector3& targetWorld,
                                      float yawOverride) const {
    const RobotBuild& b = build();
    // Safe standoff margin exceeding the artillery explosion splash radius +
    // Titan hull radius so a shell detonation can never damage the Titan itself.
    const float safeR = RocketSystem::kArtillerySplashRadius + b.radius + 3.5f;
    const float safeRSq = safeR * safeR;

    const auto distSqToTitanBody = [&](const Vector3& pt) -> float {
        const float clampedY = std::clamp(pt.y, bodyPos.y, bodyPos.y + b.topHeight);
        const float dx = pt.x - bodyPos.x;
        const float dy = pt.y - clampedY;
        const float dz = pt.z - bodyPos.z;
        return dx * dx + dy * dy + dz * dz;
    };

    // 1. Target itself lies inside the self-blast danger zone -> unsafe!
    if (distSqToTitanBody(targetWorld) <= safeRSq) return false;

    // 2. Compute exact artillery muzzle at hypothetical (bodyPos, yawOverride).
    const Vector3 pivotLocal{-b.shoulderX * 1.06f,
                             b.torsoTopY + b.torsoTopHeight * 0.72f,
                             b.shoulderZ + b.torsoTopDepth * 0.04f};
    const float r = b.lowerArmWidth * 0.62f;
    const float len = b.barrelLength * 5.20f;
    const float cy = std::cos(yawOverride);
    const float sy = std::sin(yawOverride);
    const auto localToW = [&](const Vector3& loc) -> Vector3 {
        return Vector3{
            bodyPos.x + loc.x * cy + loc.z * sy,
            bodyPos.y + loc.y,
            bodyPos.z - loc.x * sy + loc.z * cy,
        };
    };

    float pitch = 0.55f;
    const Vector3 approxOrigin = localToW(Vector3Add(
        pivotLocal, Vector3{0.0f, std::sin(pitch) * len * 1.02f, std::cos(pitch) * len * 1.02f}));
    (void)RocketSystem::computeArtilleryVelocity(approxOrigin, targetWorld, &pitch);
    const Vector3 localTip = Vector3Add(
        pivotLocal,
        Vector3{0.0f,
                std::sin(pitch) * len * 1.02f + std::cos(pitch) * r * 0.10f,
                std::cos(pitch) * len * 1.02f - std::sin(pitch) * r * 0.10f});
    const Vector3 origin = localToW(localTip);
    Vector3 vel = RocketSystem::computeArtilleryVelocity(origin, targetWorld, &pitch);

    // 3. Trace the parabolic arc through the arena: if the shell clips ANY nearby
    //    wall, ceiling, overhang, or ground within `safeR` of the Titan's body,
    //    detonating there would damage the Titan -> unsafe!
    constexpr float kStepDt = 0.08f;
    constexpr int kMaxSteps = 45;
    Vector3 cur = origin;
    for (int step = 0; step < kMaxSteps; ++step) {
        vel.y -= RocketSystem::kArtilleryGravity * kStepDt;
        const Vector3 delta = Vector3Scale(vel, kStepDt);
        const float segLen = Vector3Length(delta);
        if (segLen < 1e-4f) break;
        const Vector3 dir = Vector3Scale(delta, 1.0f / segLen);
        Vector3 next = Vector3Add(cur, delta);

        bool hit = false;
        Vector3 impact = next;
        float bestT = segLen;
        if (arena_ != nullptr) {
            const Ray segRay{cur, dir};
            for (const BuildingPiece* piece : arena_->rayCandidates(cur, dir, bestT)) {
                if (piece == nullptr || piece->health <= 0.0f) continue;
                const float pt = piece->rayHit(segRay, bestT, nullptr);
                if (pt >= 0.0f && pt < bestT) {
                    bestT = pt;
                    impact = Vector3Add(cur, Vector3Scale(dir, bestT));
                    hit = true;
                }
            }
            for (const BoundingBox& box : arena_->obstacles()) {
                const float ot = geom::rayAabb(cur, dir, box, bestT);
                if (ot >= 0.0f && ot < bestT) {
                    bestT = ot;
                    impact = Vector3Add(cur, Vector3Scale(dir, bestT));
                    hit = true;
                }
            }
            float bDist = bestT;
            if (arena_->rayHitBasement(segRay, bestT, bDist) && bDist < bestT) {
                bestT = bDist;
                impact = Vector3Add(cur, Vector3Scale(dir, bestT));
                hit = true;
            }
        }
        if (next.y <= 0.0f && cur.y > 0.0f) {
            const float gt = cur.y / std::max(1e-4f, cur.y - next.y);
            const float gDist = gt * segLen;
            if (gDist <= bestT) {
                impact = Vector3Add(cur, Vector3Scale(dir, gDist));
                impact.y = 0.0f;
                hit = true;
            }
        }
        if (hit) {
            return distSqToTitanBody(impact) > safeRSq;
        }
        cur = next;
        // Once the shell has safely escaped well past the Titan's blast radius
        // while still climbing or traveling away, the launch cannot self-damage.
        if (vel.y >= 0.0f && distSqToTitanBody(cur) > (safeR + 12.0f) * (safeR + 12.0f)) {
            return true;
        }
    }
    return true;
}

std::optional<Vector3> AIRobot::findSafeArtilleryPosition(
    const Vector3& targetWorld) const {
    const float r = build().radius;
    const float bodyH = build().topHeight;
    static constexpr float kRadii[3] = {18.0f, 32.0f, 48.0f};
    constexpr int kAngles = 12;

    std::optional<Vector3> best;
    float bestScore = 1e30f;

    for (const float rad : kRadii) {
        for (int i = 0; i < kAngles; ++i) {
            const float ang = (2.0f * PI * static_cast<float>(i)) / static_cast<float>(kAngles);
            const Vector3 cand{position.x + std::cos(ang) * rad,
                               position.y,
                               position.z + std::sin(ang) * rad};
            if (arena_ != nullptr) {
                const float half = arena_->size() * 0.5f - r - 2.0f;
                if (std::fabs(cand.x) > half || std::fabs(cand.z) > half) continue;
                if (arena_->isBlockedXZAt(cand, r * 0.9f, cand.y, bodyH)) continue;
            }
            const float distToTarget = Vector3Distance(
                Vector3{cand.x, 0.0f, cand.z}, Vector3{targetWorld.x, 0.0f, targetWorld.z});
            if (distToTarget > RocketSystem::kArtilleryMaxRange - 6.0f) continue;

            const float candYaw =
                std::atan2(targetWorld.x - cand.x, targetWorld.z - cand.z);
            if (!isArtilleryShotSafeFrom(cand, targetWorld, candYaw)) continue;

            // Prefer the closest safe firing position so repositioning is brisk.
            const float score = rad + std::fabs(distToTarget - 65.0f) * 0.05f;
            if (score < bestScore) {
                bestScore = score;
                best = cand;
            }
        }
        if (best.has_value()) return best;
    }
    return best;
}

void AIRobot::fireSingleGatlingBolt() {
    if (fireCallbacks_.empty()) return;
    const bool leftAlive = !parts[static_cast<int>(RobotPart::ArmL)].destroyed;
    const bool rightAlive = !parts[static_cast<int>(RobotPart::ArmR)].destroyed;
    if (!leftAlive && !rightAlive) return;

    bool useLeft = gatlingNextLeft_;
    if (useLeft && !leftAlive) useLeft = false;
    if (!useLeft && !rightAlive) useLeft = true;
    gatlingNextLeft_ = !useLeft;

    const RobotBuild& b = build();
    const Vector3 muzzle = rig.muzzleWorld(useLeft);
    // Natural rotary-barrel dispersion so the 100/s laser torrent scatters across the chassis.
    const Vector3 scatteredAim = scatterAimPoint(muzzle, aimTarget_, 1.25f);
    const float laserMult = powerCharge.damageMultiplierFor(ReactorChargeType::Laser);
    const int laserTier = powerCharge.tierFor(ReactorChargeType::Laser);
    const LaserShot shot{
        useLeft ? muzzle : Vector3{},
        useLeft ? Vector3{} : muzzle,
        scatteredAim,
        this,
        useLeft,
        !useLeft,
        Vector3{},
        Vector3{},
        false,
        false,
        b.weaponRange,
        b.weaponDamage * laserMult,
        kGatlingEnergyCost,
        LaserWeaponKind::Gatling,
        laserTier,
    };
    for (const auto& callback : fireCallbacks_) {
        callback(shot);
    }
}

void AIRobot::fireArtillery(const Vector3& targetWorld) {
    if (artilleryCallbacks_.empty() || artilleryCooldownTimer_ > 0.0f) return;
    if (parts[static_cast<int>(RobotPart::Torso)].destroyed) return;

    // First pass computes ballistic launch elevation; second pass samples the
    // exact elevated barrel muzzle position so the shell leaves the cannon tip.
    float pitch = 0.55f;
    (void)RocketSystem::computeArtilleryVelocity(rig.artilleryMuzzleWorld(), targetWorld, &pitch);
    artilleryTargetPitch_ = pitch;
    rig.artilleryPitch = pitch;

    const Vector3 origin = rig.artilleryMuzzleWorld();
    const Vector3 launchVel =
        RocketSystem::computeArtilleryVelocity(origin, targetWorld, &pitch);
    artilleryTargetPitch_ = pitch;
    rig.artilleryPitch = pitch;

    artilleryCooldownTimer_ = kArtilleryCooldown;
    for (auto& cb : artilleryCallbacks_) {
        cb(origin, launchVel);
    }
}

void AIRobot::updateShoulderTurret(float dt, const std::vector<AiTargetSnapshot>& targets) {
    if (shoulderTurretCooldownTimer_ > 0.0f) {
        shoulderTurretCooldownTimer_ = std::max(0.0f, shoulderTurretCooldownTimer_ - dt);
    }
    if (health <= 0.0f || parts[static_cast<int>(RobotPart::Torso)].destroyed ||
        lod_ == AiLod::Dormant) {
        return;
    }
    if (isPanicking() && cachedIntent_.crouch) {
        return;
    }

    // Independently acquire the closest living hostile within 350u rifle range
    // (or any living AI robot inside detection range when panicking).
    const Vector3 pivotW = rig.shoulderTurretPivotWorld();
    const AiTargetSnapshot* bestTarget = nullptr;
    float bestScore = 1e30f;
    for (const AiTargetSnapshot& candidate : targets) {
        if (candidate.entity == nullptr || candidate.entity == this || candidate.dead) {
            continue;
        }
        if (isPanicking()) {
            if (candidate.isPlayer) continue;
        } else if (candidate.teamId == teamId) {
            continue;
        }
        const float dist = Vector3Distance(pivotW, candidate.position);
        if (dist > LaserSystem::kRifleRange || dist < 4.0f) continue;
        const float score = dist - (!isPanicking() && candidate.isPlayer ? 80.0f : 0.0f);
        if (score < bestScore) {
            bestScore = score;
            bestTarget = &candidate;
        }
    }

    if (bestTarget == nullptr) {
        // Gently return turret to forward standby orientation when no hostile in range.
        rig.shoulderTurretYaw +=
            wrapAngle(0.0f - rig.shoulderTurretYaw) * (1.0f - std::exp(-3.5f * dt));
        rig.shoulderTurretPitch +=
            (0.0f - rig.shoulderTurretPitch) * (1.0f - std::exp(-3.5f * dt));
        return;
    }

    const float dist = Vector3Distance(pivotW, bestTarget->position);
    const float leadT = std::min(dist / LaserSystem::kRifleBoltSpeed, 1.5f) * 0.55f;
    // Aim the Titan's independent dual-rifle shoulder turret across intact parts
    // of the target, weighted heavily toward torso/arms/legs so headshots stay rare.
    static constexpr RobotPart kTurretCycle[8] = {
        RobotPart::Torso, RobotPart::ArmL, RobotPart::LegR, RobotPart::Torso,
        RobotPart::ArmR,  RobotPart::LegL, RobotPart::Torso, RobotPart::Head,
    };
    const int cycleSlot = static_cast<int>(std::floor(GetTime() * 0.45)) % 8;
    RobotPart turretPart = RobotPart::Torso;
    for (int offset = 0; offset < 8; ++offset) {
        const RobotPart cand = kTurretCycle[(cycleSlot + offset) % 8];
        if (!bestTarget->partDestroyed[static_cast<int>(cand)]) {
            turretPart = cand;
            break;
        }
    }
    const Vector3 baseAim = bestTarget->hasPartCenters
        ? bestTarget->partCenters[static_cast<int>(turretPart)]
        : Vector3{bestTarget->position.x,
                  bestTarget->position.y + bestTarget->torsoHeight,
                  bestTarget->position.z};
    const Vector3 targetAim{
        baseAim.x + bestTarget->velocity.x * leadT,
        baseAim.y,
        baseAim.z + bestTarget->velocity.z * leadT,
    };

    // Transform target direction into Titan body-local space (+Z forward, +X left shoulder).
    const Vector3 worldDelta = Vector3Subtract(targetAim, pivotW);
    const float deltaLen = Vector3Length(worldDelta);
    if (deltaLen < 1.0f) return;
    const Vector3 worldDir = Vector3Scale(worldDelta, 1.0f / deltaLen);

    const float cosY = std::cos(-yaw);
    const float sinY = std::sin(-yaw);
    const Vector3 localDir{
        worldDir.x * cosY + worldDir.z * sinY,
        worldDir.y,
        -worldDir.x * sinY + worldDir.z * cosY,
    };
    const float horiz = std::sqrt(localDir.x * localDir.x + localDir.z * localDir.z);
    float desiredYaw = std::atan2(localDir.x, localDir.z);
    float desiredPitch =
        std::clamp(std::atan2(localDir.y, std::max(horiz, 1e-4f)), -0.68f, 0.85f);

    // Clamp visual turret slew away from the Titan's own head/torso/artillery
    // (-X wedge) so the barrels never swing through the Titan's own body.
    if (desiredYaw < -0.22f && desiredPitch < 0.34f) {
        desiredYaw = (desiredYaw > -PI * 0.5f) ? -0.22f : -PI + 0.22f;
    }

    const float slewBlend = 1.0f - std::exp(-7.5f * dt);
    rig.shoulderTurretYaw =
        wrapAngle(rig.shoulderTurretYaw + wrapAngle(desiredYaw - rig.shoulderTurretYaw) * slewBlend);
    rig.shoulderTurretPitch += (desiredPitch - rig.shoulderTurretPitch) * slewBlend;

    // Fire twin rifles only when tracked onto the target AND the authoritative
    // self-occlusion guard confirms neither barrel shoots through the Titan.
    const float yawErr = std::fabs(wrapAngle(desiredYaw - rig.shoulderTurretYaw));
    const float pitchErr = std::fabs(desiredPitch - rig.shoulderTurretPitch);
    if (shoulderTurretCooldownTimer_ <= 0.0f && !shoulderTurretCallbacks_.empty() &&
        yawErr < 0.24f && pitchErr < 0.24f &&
        rig.canShoulderTurretFireAt(targetAim)) {
        const float laserMult = powerCharge.damageMultiplierFor(ReactorChargeType::Laser);
        const int laserTier = powerCharge.tierFor(ReactorChargeType::Laser);
        const Vector3 scatteredTurretAim = scatterAimPoint(pivotW, targetAim, 0.95f);
        const LaserShot shot{
            rig.shoulderTurretMuzzleWorld(false),  // left rifle barrel
            rig.shoulderTurretMuzzleWorld(true),   // right rifle barrel
            scatteredTurretAim,
            this,
            true,
            true,
            Vector3{},
            Vector3{},
            false,
            false,
            LaserSystem::kRifleRange,
            LaserSystem::kRifleDamage * laserMult,
            0.0f,  // independent turret runs on its own auxiliary capacitor
            LaserWeaponKind::Rifle,
            laserTier,
        };
        shoulderTurretCooldownTimer_ = kShoulderTurretCooldown;
        for (const auto& cb : shoulderTurretCallbacks_) {
            cb(shot);
        }
    }
}

void AIRobot::updateShoulderMissiles(float dt, const std::vector<AiTargetSnapshot>& targets) {
    if (missileCooldownTimer_ > 0.0f) {
        missileCooldownTimer_ = std::max(0.0f, missileCooldownTimer_ - dt);
    }
    rig.shoulderMissileLoaded = (missileCooldownTimer_ <= 0.0f);

    if (health <= 0.0f || parts[static_cast<int>(RobotPart::Torso)].destroyed ||
        lod_ == AiLod::Dormant || (isPanicking() && cachedIntent_.crouch)) {
        missileLock_.reset();
        return;
    }

    const Vector3 eyePos = rig.eyeWorld();
    Vector3 aimDir = Vector3Subtract(aimTarget_, eyePos);
    if (Vector3LengthSqr(aimDir) < 1e-6f) {
        aimDir = Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
    } else {
        aimDir = Vector3Normalize(aimDir);
    }

    // Track which enemy robot the AI's reticle/aim line is holding on (within 500u & LOS).
    // Throttle full 3D LOS checks to 10 Hz (missile lock takes 0.5-1.0s).
    missileLosTimer_ -= dt;
    const bool runLosCheck = (missileLosTimer_ <= 0.0f);
    if (runLosCheck) missileLosTimer_ = 0.10f;

    const Damageable* reticleEnemy = nullptr;
    float bestDot = 0.945f;  // ~19 deg reticle cone for AI tracking
    const AiTargetSnapshot* lockedSnap = nullptr;
    bool trackedValid = false;

    const float maxMslRange =
        (partTiers_.shoulderMissile >= 2) ? RocketSystem::kMissileT2MaxRange
                                          : RocketSystem::kMissileMaxRange;
    for (const AiTargetSnapshot& cand : targets) {
        if (cand.entity == nullptr || cand.dead || cand.teamId == teamId) continue;
        const Vector3 chest = Vector3Add(cand.position, Vector3{0.0f, cand.torsoHeight, 0.0f});
        const float dist = Vector3Distance(eyePos, chest);
        const bool inRange = dist <= maxMslRange && dist >= 6.0f;

        if (cand.entity == missileLock_.target) {
            if (inRange) {
                trackedValid = true;
                lockedSnap = &cand;
            }
        }
        if (!inRange) continue;

        const Vector3 toCand = Vector3Scale(Vector3Subtract(chest, eyePos), 1.0f / dist);
        const float dot = Vector3DotProduct(aimDir, toCand);
        if (dot > bestDot) {
            if (!runLosCheck) {
                if (cand.entity == missileCachedReticleTarget_) {
                    bestDot = dot;
                    reticleEnemy = cand.entity;
                }
            } else if (tacticalMap_ == nullptr || tacticalMap_->lineOfSight(eyePos, chest)) {
                bestDot = dot;
                reticleEnemy = cand.entity;
            }
        }
    }
    if (runLosCheck) {
        missileCachedReticleTarget_ = reticleEnemy;
    }

    missileLock_.update(dt, reticleEnemy, trackedValid);

    if (missileLock_.isLocked() && missileCooldownTimer_ <= 0.0f &&
        lockedSnap != nullptr && !missileCallbacks_.empty()) {
        const Vector3 targetChest = Vector3Add(
            lockedSnap->position, Vector3{0.0f, lockedSnap->torsoHeight, 0.0f});
        const bool mounts[2] = {rig.hasShoulderMissile(true), rig.hasShoulderMissile(false)};
        missileCooldownTimer_ =
            (partTiers_.shoulderMissile >= 2) ? RocketSystem::kMissileT2Cooldown
                                              : RocketSystem::kMissileCooldown;
        rig.shoulderMissileLoaded = false;
        missileLock_.reset();

        for (int sIdx = 0; sIdx < 2; ++sIdx) {
            if (!mounts[sIdx]) continue;
            const bool useRight = (sIdx == 0);
            MissileLaunchEvent ev{};
            for (int t = 0; t < 3; ++t) {
                ev.origins[t] = rig.missileMuzzleWorld(useRight, t);
            }
            ev.target = lockedSnap->entity;
            ev.targetPos = targetChest;
            ev.targetAimHeight = lockedSnap->torsoHeight;

            const Vector3 podCenter = ev.origins[1];
            const bool directClear =
                (tacticalMap_ == nullptr || tacticalMap_->lineOfSight(podCenter, targetChest));
            if (directClear) {
                Vector3 d = Vector3Subtract(targetChest, podCenter);
                ev.launchDirection = (Vector3LengthSqr(d) > 1e-6f)
                                         ? Vector3Normalize(d)
                                         : Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
            } else {
                // Building blocks direct line of sight: loft the 3-missile salvo upward
                // at ~48 deg so it arcs cleanly over the building and homes onto the target!
                Vector3 horiz{targetChest.x - podCenter.x, 0.0f, targetChest.z - podCenter.z};
                const float hLen = Vector3Length(horiz);
                if (hLen > 1e-4f) {
                    horiz = Vector3Scale(horiz, 1.0f / hLen);
                } else {
                    horiz = Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
                }
                constexpr float kLoftPitch = 0.84f;  // ~48 deg upward arc over buildings
                ev.launchDirection = Vector3Normalize(Vector3{
                    horiz.x * std::cos(kLoftPitch),
                    std::sin(kLoftPitch),
                    horiz.z * std::cos(kLoftPitch),
                });
            }
            for (const auto& cb : missileCallbacks_) {
                cb(ev);
            }
        }
    }
}

void AIRobot::fireShoulderRocket() {
    if (rocketCallbacks_.empty() || rocketCooldownTimer_ > 0.0f) return;
    if (parts[static_cast<int>(RobotPart::Torso)].destroyed) return;

    const bool fireRight = build().shoulderRocketRight;
    const bool fireLeft = build().shoulderRocketLeft;
    if (!fireRight && !fireLeft) return;

    rocketCooldownTimer_ =
        kShoulderRocketCooldown *
        (partTiers_.shoulderRocket >= 2 ? RobotPartTiers::kTier2CostMult : 1.0f);
    rig.shoulderRocketLoaded = false;

    const auto launchPod = [&](bool rightSide) {
        const Vector3 origin = rig.rocketMuzzleWorld(rightSide);
        Vector3 dir = Vector3Subtract(aimTarget_, origin);
        if (Vector3LengthSqr(dir) < 1e-6f) {
            dir = Vector3{std::sin(yaw), 0.0f, std::cos(yaw)};
        } else {
            dir = Vector3Normalize(dir);
        }
        for (auto& cb : rocketCallbacks_) cb(origin, dir);
    };

    if (fireRight) launchPod(true);
    if (fireLeft) launchPod(false);
}

bool AIRobot::tryJump() {
    if (!grounded_ || speedScale() <= 0.0f) return false;
    const float height = robotMove::kJumpHeight * speedScale();
    verticalVelocity_ = std::sqrt(2.0f * robotMove::kJumpGravity * height);
    grounded_ = false;
    jumpjetActive_ = false;
    rig.startJumpCrouch();
    return true;
}

bool AIRobot::tryActivateJumpjet() {
    if (!jumpJetsInstalled_ || grounded_ || jumpjetActive_ || speedScale() < 1.0f ||
        jumpjetFuel_ <= 0.0f) {
        return false;
    }
    jumpjetActive_ = true;
    jumpjetRegenTimer_ = robotMove::kJumpjetRegenDelay;
    return true;
}

void AIRobot::updateVerticalMotion(float dt) {
    // Ground under the feet: basement + ramp when inside basement footprint
    // below street level, or highway / walkable building floors / sand dunes /
    // traversable craters on the surface (same as player).
    float ground = 0.0f;
    const bool inBasementZone =
        arena_ != nullptr && arena_->inBasementHorizontalBounds(position.x, position.z, 6.0f);
    const bool undergroundBasement = inBasementZone && position.y < -0.45f;
    if (arena_ != nullptr) {
        ground = arena_->basementGroundHeight(position, position.y,
                                              robotMove::kMaxStepUp, nullptr);
    }
    if (!undergroundBasement &&
        (arena_ == nullptr || !arena_->inBasementRampOpening(position.x, position.z, 0.35f))) {
        if (arena_ != nullptr) {
            const float terrain = arena_->terrainGroundHeight(position);
            if (std::fabs(terrain) > 1e-4f) {
                ground = (ground < -0.01f) ? std::max(ground, terrain) : terrain;
            }
        }
        if (highway_ != nullptr) {
            const float h = highway_->groundHeight(position, position.y,
                                                   robotMove::kMaxStepUp, nullptr);
            if (h > 1e-4f) ground = std::max(ground, h);
        }
        if (arena_ != nullptr) {
            const float f = arena_->floorGroundHeight(position, position.y,
                                                      robotMove::kMaxStepUp);
            if (f > 1e-4f) ground = std::max(ground, f);
        }
    }

    if (grounded_) {
        if (position.y - ground > robotMove::kMaxStepUp) {
            grounded_ = false;  // walked off an edge: fall from here
        } else {
            position.y = ground;
            verticalVelocity_ = 0.0f;
            return;
        }
    }

    verticalVelocity_ -= robotMove::kJumpGravity * dt;
    if (jumpjetActive_) {
        verticalVelocity_ += (robotMove::kJumpjetThrust * jumpjetThrustScale_) * dt;
        verticalVelocity_ =
            std::min(verticalVelocity_, robotMove::kJumpjetMaxRise * jumpjetThrustScale_);
    } else {
        verticalVelocity_ = std::max(verticalVelocity_, -robotMove::kJumpTerminalFall);
    }

    const float previousY = position.y;
    position.y += verticalVelocity_ * dt;

    // Jump-through: rising into a FloorPanel slab from below breaks it at
    // once and keeps the climb going (same as the player).
    if (arena_ != nullptr && verticalVelocity_ > 0.0f) {
        BuildingPiece* slab = nullptr;
        const float underside =
            arena_->floorUndersideAbove(position, previousY, &slab);
        if (slab != nullptr && position.y + build().topHeight >= underside - 0.05f) {
            damageSystem_.applyDamage(*slab, 1.0e6f, position);
        }
    }

    // Ceiling bonk: rising into the deck underside or basement roof stops climb.
    if (highway_ != nullptr && verticalVelocity_ > 0.0f) {
        const float ceiling = highway_->ceilingAbove(position, previousY);
        if (position.y >= ceiling - 0.05f) {
            position.y = ceiling - 0.05f;
            verticalVelocity_ = 0.0f;
        }
    }
    if (arena_ != nullptr && verticalVelocity_ > 0.0f) {
        const float bCeiling = arena_->basementCeilingAbove(position, previousY);
        const float maxFootY = bCeiling - build().topHeight - 0.05f;
        if (bCeiling < 1.0e20f && position.y >= maxFootY) {
            position.y = std::max(ground, maxFootY);
            verticalVelocity_ = 0.0f;
        }
    }

    if (position.y > ground) return;

    position.y = ground;
    grounded_ = true;
    jumpjetActive_ = false;
    if (verticalVelocity_ < -3.0f) rig.triggerLanding();
    verticalVelocity_ = 0.0f;
}

void AIRobot::updateJumpjetFuel(float dt) {
    if (jumpjetActive_) {
        jumpjetFuel_ = std::max(0.0f, jumpjetFuel_ - dt);
        jumpjetRegenTimer_ = robotMove::kJumpjetRegenDelay;
        if (jumpjetFuel_ <= 0.0f) jumpjetActive_ = false;
        return;
    }

    if (jumpjetRegenTimer_ > 0.0f) {
        jumpjetRegenTimer_ = std::max(0.0f, jumpjetRegenTimer_ - dt);
    }
    const float maxJet = maxJumpjetFuel_;
    if (jumpjetRegenTimer_ <= 0.0f && jumpjetFuel_ < maxJet) {
        jumpjetFuel_ =
            std::min(maxJet, jumpjetFuel_ + robotMove::kJumpjetRegenRate * dt);
    }
}

void AIRobot::updateDashFuel(float dt) {
    if (!canDash()) {
        dashFuel_ = 0.0f;
        dashRegenTimer_ = 0.0f;
        return;
    }
    if (dashing_) return;  // fuel refills continuously once a dash ends

    const float maxDash = build().maxDashFuel;
    if (maxDash <= 1e-4f) {
        dashFuel_ = 0.0f;
        dashRegenTimer_ = 0.0f;
        return;
    }
    if (dashFuel_ < maxDash) {
        dashFuel_ = std::min(
            maxDash,
            dashFuel_ + (maxDash / robotMove::kDashCooldown) * dt);
    }
    dashRegenTimer_ =
        (dashFuel_ < maxDash)
            ? ((maxDash - dashFuel_) / maxDash) *
                  robotMove::kDashCooldown
            : 0.0f;
}

void AIRobot::draw(RigLod lod) const { rig.draw(lod); }

void AIRobot::noteAllyBlockedShot() { tactics_.noteAllyBlockedShot(); }

void AIRobot::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    if (amount > 0.0f && health > 0.0f) rig.flashTimer = kDamageFlashTime;
    activeTimer_ = kLodCombatMemory;  // took a hit: full sim
    parts[static_cast<int>(RobotPart::Torso)].health = health;
    if (health <= 0.0f) {
        parts[static_cast<int>(RobotPart::Torso)].destroyed = true;
        if (deathCause_ == RobotDeathCause::None) {
            deathCause_ = RobotDeathCause::TorsoExploded;
        }
    }
}

void AIRobot::takeShieldDamage(float absorbed, const Vector3& /*hitPoint*/) {
    if (health > 0.0f) rig.shieldFlashTimer = kShieldFlashTime;
    activeTimer_ = kLodCombatMemory;  // shield absorbed a hit: full sim

    // New Game panic trigger: when shields drop from > 0 to 0, roll a 20% chance
    // to enter Panic for 20 seconds (attacking any nearby AI robot or crouching still).
    if (panicEnabled_ && health > 0.0f && absorbed > 0.0f &&
        shield <= 0.0f && panicTimer_ <= 0.0f) {
        const bool triggered =
            (panicRollOverride_ > 0)
                ? true
                : ((panicRollOverride_ < 0) ? false : (GetRandomValue(0, 99) < 20));
        if (triggered) {
            panicTimer_ = kPanicDuration;
            activeTimer_ = std::max(activeTimer_, kPanicDuration);
            thinkAccumulator_ = kAiThinkInterval * 2.0f;  // react on the very next update
        }
    }
}

void AIRobot::takePartDamage(RobotPart part, float amount, const Vector3& /*hitPoint*/) {
    // `amount` is the post-shield damage; the shield never removes section HP.
    if (health <= 0.0f || amount <= 0.0f) return;
    activeTimer_ = kLodCombatMemory;  // took a hit: full sim
    PartVitals& vital = parts[static_cast<int>(part)];
    if (vital.destroyed) return;

    vital.health = std::max(0.0f, vital.health - amount);
    rig.flashTimer = kDamageFlashTime;
    if (vital.health > 0.0f) {
        if (part == RobotPart::Torso) health = vital.health;  // torso mirrors overall health
        return;
    }

    // The section just died — apply its destruction effect.
    vital.destroyed = true;
    switch (part) {
        case RobotPart::Torso:
            deathCause_ = RobotDeathCause::TorsoExploded;
            health = 0.0f;
            break;
        case RobotPart::Head:
            deathCause_ = RobotDeathCause::HeadDestroyed;
            health = 0.0f;
            break;
        case RobotPart::ArmL:
        case RobotPart::ArmR: {
            const bool left = part == RobotPart::ArmL;
            rig.armDestroyed[left ? 0 : 1] = true;
            if (debris_ != nullptr) {
                debris_->spawnBurst(rig.armBurstPoint(left),
                                    kArmDebrisSize * (build().radius / kRobotRadius),
                                    kArmDebrisCount, PieceType::Count);
            }
            break;
        }
        case RobotPart::LegL:
        case RobotPart::LegR:
            rig.legDestroyed[part == RobotPart::LegL ? 0 : 1] = true;
            break;
        default:
            break;
    }
}

float AIRobot::speedScale() const {
    const bool leftDead = parts[static_cast<int>(RobotPart::LegL)].destroyed;
    const bool rightDead = parts[static_cast<int>(RobotPart::LegR)].destroyed;
    if (leftDead && rightDead) return kRobotNoLegSpeedScale;
    if (leftDead || rightDead) return kRobotOneLegSpeedScale;
    return 1.0f;
}

float AIRobot::dashSpeedScale() const {
    const float walkScale = speedScale();
    return (walkScale > 0.0f) ? walkScale : robotMove::kNoLegDashSpeedScale;
}

void AIRobot::cancelDash() {
    if (!dashing_) return;
    dashing_ = false;
    dashDistTraveled_ = 0.0f;
    const float maxDash = std::max(0.01f, build().maxDashFuel);
    dashRegenTimer_ = ((maxDash - dashFuel_) / maxDash) * robotMove::kDashCooldown;
}

void AIRobot::applyDashStumble(const Vector3& worldDir, float speed, float duration,
                               float localPitchRad, float localRollRad) {
    cancelDash();
    lod_ = AiLod::Active;
    activeTimer_ = std::max(activeTimer_, kLodCombatMemory);
    const float len = std::hypot(worldDir.x, worldDir.z);
    if (len > 1e-4f) {
        stumbleVel_ = Vector3{(worldDir.x / len) * speed, 0.0f, (worldDir.z / len) * speed};
    } else {
        stumbleVel_ = Vector3{};
    }
    stumbleDuration_ = std::max(0.15f, duration);
    stumbleTimer_ = stumbleDuration_;
    stumbleLocalPitch_ = localPitchRad;
    stumbleLocalRoll_ = localRollRad;
    rig.stumblePitch = localPitchRad * 0.65f;
    rig.stumbleRoll = localRollRad * 0.65f;
}

float AIRobot::totalPartsHealth() const {
    float total = 0.0f;
    for (const PartVitals& vital : parts) total += vital.health;
    return total;
}

Vector3 AIRobot::scatterAimPoint(const Vector3& muzzlePos,
                                 const Vector3& rawAim,
                                 float spreadScale) {
    auto nextSigned = [&]() -> float {
        uint32_t x = fireSpreadRng_ ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this) >> 4);
        if (x == 0u) x = 0x6d2b79f5u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        fireSpreadRng_ = x;
        return (static_cast<float>(x & 0x00ffffffu) / 8388608.0f) - 1.0f;
    };

    const Vector3 delta = Vector3Subtract(rawAim, muzzlePos);
    const float dist = Vector3Length(delta);
    if (dist < 1.0f) return rawAim;
    const Vector3 dir = Vector3Scale(delta, 1.0f / dist);
    const Vector3 worldUp =
        std::fabs(dir.y) > 0.95f ? Vector3{1.0f, 0.0f, 0.0f} : Vector3{0.0f, 1.0f, 0.0f};
    const Vector3 right = Vector3Normalize(Vector3CrossProduct(dir, worldUp));
    const Vector3 up = Vector3CrossProduct(right, dir);

    // Triangular bell-curved scatter (average of 2 uniform draws) spreads fire
    // across the target robot's torso, arms, and legs with a slight downward
    // center-of-mass bias so enemy robots don't repeatedly bullseye the head.
    const float rx = (nextSigned() + nextSigned()) * 0.5f;
    const float ry = (nextSigned() + nextSigned()) * 0.5f;
    const float horizSpan = (1.10f + dist * 0.036f) * spreadScale;
    const float vertSpan = (0.95f + dist * 0.028f) * spreadScale;
    const float centerBiasY = -0.32f * spreadScale;

    Vector3 scattered = Vector3Add(rawAim, Vector3Scale(right, rx * horizSpan));
    scattered = Vector3Add(scattered, Vector3Scale(up, ry * vertSpan + centerBiasY));
    return scattered;
}

void AIRobot::fire() {
    if (fireCallbacks_.empty()) return;

    const RobotBuild& b = build();
    const bool singleTwoHanded =
        b.weaponLoadout == WeaponLoadout::TwoHandedRifle ||
        b.weaponLoadout == WeaponLoadout::TwoHandedPistol;
    const bool leftAlive = !parts[static_cast<int>(RobotPart::ArmL)].destroyed;
    const bool rightAlive = !parts[static_cast<int>(RobotPart::ArmR)].destroyed;
    const bool hasShoulderLasers = b.shoulderLasers && health > 0.0f;
    const bool hasShoulderLaserLeft = b.shoulderLaserLeft && health > 0.0f;
    const bool fireShoulderL = hasShoulderLasers || hasShoulderLaserLeft;
    const bool fireShoulderR = hasShoulderLasers;
    const bool fireLeftSlot =
        singleTwoHanded ? false : (leftAlive && rig.handWeaponVisible[0]);
    const bool fireRightSlot =
        singleTwoHanded ? (rightAlive || leftAlive)
                        : (rightAlive && rig.handWeaponVisible[1]);
    if (!fireLeftSlot && !fireRightSlot && !fireShoulderL && !fireShoulderR) return;

    const float laserMult = powerCharge.damageMultiplierFor(ReactorChargeType::Laser);
    const int laserTier = powerCharge.tierFor(ReactorChargeType::Laser);
    float spreadScale = 1.0f;
    if (b.weaponLoadout == WeaponLoadout::DualGatlings) {
        spreadScale = 1.30f;
    } else if (b.weaponLoadout == WeaponLoadout::TwoHandedRifle ||
               b.weaponLoadout == WeaponLoadout::DualRifles) {
        spreadScale = 0.90f;
    }
    const Vector3 leftMuzzle = rig.muzzleWorld(true);
    const Vector3 rightMuzzle = rig.muzzleWorld(false);
    const Vector3 shoulderLeftMuzzle =
        hasShoulderLasers ? rig.muzzleShoulderWorld(true)
                          : (hasShoulderLaserLeft ? rig.shoulderLaserLeftMuzzleWorld() : Vector3{});
    const Vector3 refMuzzle =
        fireRightSlot ? rightMuzzle
                      : (fireLeftSlot ? leftMuzzle
                                      : (fireShoulderL ? shoulderLeftMuzzle
                                                       : rig.muzzleShoulderWorld(false)));
    const Vector3 scatteredAim = scatterAimPoint(refMuzzle, aimTarget_, spreadScale);
    const LaserShot shot{
        leftMuzzle,
        rightMuzzle,
        scatteredAim,
        this,
        fireLeftSlot,
        fireRightSlot,
        shoulderLeftMuzzle,
        hasShoulderLasers ? rig.muzzleShoulderWorld(false) : Vector3{},
        fireShoulderL,
        fireShoulderR,
        b.weaponRange,
        b.weaponDamage * laserMult,
        handWeaponEnergyCost_,
        LaserWeaponKind::Handgun,
        laserTier,
    };
    for (const auto& callback : fireCallbacks_) {
        callback(shot);
    }
}

void AIRobot::drawDebug3D() const {
    const AiDebugInfo& info = debugInfo();

    const std::vector<Vector3>& path = debugPath();
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        DrawLine3D(Vector3Add(path[i], Vector3{0.0f, 0.12f, 0.0f}),
                   Vector3Add(path[i + 1], Vector3{0.0f, 0.12f, 0.0f}),
                   ColorHex(0xffd23f));
    }
    for (const Vector3& node : path) {
        DrawSphere(Vector3Add(node, Vector3{0.0f, 0.12f, 0.0f}), 0.12f, ColorHex(0xffd23f));
    }

    if (info.hasLastKnown) {
        DrawSphere(Vector3Add(info.lastKnown, Vector3{0.0f, 1.0f, 0.0f}), 0.35f,
                   ColorHex(0xff4d4d));
    }
    if (info.hasCover) {
        DrawSphere(Vector3Add(info.cover, Vector3{0.0f, 0.25f, 0.0f}), 0.32f,
                   ColorHex(0x4da3ff));
    }
    if (info.hasPeek) {
        DrawSphere(Vector3Add(info.peek, Vector3{0.0f, 0.25f, 0.0f}), 0.27f,
                   ColorHex(0x50d890));
    }
    if (info.hasFlank) {
        DrawSphere(Vector3Add(info.flank, Vector3{0.0f, 0.25f, 0.0f}), 0.30f,
                   ColorHex(0xd75cff));
    }
    if (info.evading) {
        DrawLine3D(Vector3Add(position, Vector3{0.0f, 0.2f, 0.0f}),
                   Vector3Add(aimTarget_, Vector3{0.0f, 0.0f, 0.0f}), ColorHex(0xff9b3d));
    }
}

void AIRobot::drawDebugHud() const {
    const AiDebugInfo& info = debugInfo();
    constexpr int kX = 16;
    constexpr int kY = 16;
    constexpr int kWidth = 330;
    constexpr int kHeight = 250;
    DrawRectangle(kX, kY, kWidth, kHeight, Color{0, 0, 0, 175});
    DrawRectangleLines(kX, kY, kWidth, kHeight, ColorHex(0xffd23f));

    int y = kY + 10;
    auto line = [&](const char* text, Color color = RAYWHITE) {
        DrawText(text, kX + 10, y, 14, color);
        y += 18;
    };

    line(TextFormat("AI TEAM %d: %s [%s]", teamId, aiStateName(info.state),
                    aiLodName(info.lod)),
         ColorHex(0xffd23f));
    line(TextFormat("target: %s%s   visible: %s", info.hasTarget ? "yes" : "no",
                    info.targetIsPlayer ? " (player)" : "", info.targetVisible ? "yes" : "no"));
    line(TextFormat("since seen: %.1fs   team: %d", info.timeSinceSeen, info.targetTeam));
    line(TextFormat("distance: %.1f   path: %d%s", info.distanceToTarget, info.pathNodes,
                    info.pathValid ? "" : " (direct)"));
    line(TextFormat("evading: %s   shot: %s", info.evading ? "yes" : "no",
                    info.shotBlocked ? "blocked" : "clear"),
         info.shotBlocked ? ColorHex(0xffb05c) : RAYWHITE);
    line(TextFormat("dash: %s   jet: %s   crouch: %s   deck: %s", info.dashing ? "yes" : "no",
                    info.jetting ? "yes" : "no", info.crouching ? "yes" : "no",
                    info.elevated ? "yes" : "no"));
    if (info.hasLastKnown) {
        line(TextFormat("last known: %.1f, %.1f", info.lastKnown.x, info.lastKnown.z));
    }
    if (info.hasCover) {
        line(TextFormat("cover: %.1f, %.1f", info.cover.x, info.cover.z), ColorHex(0x8ad8ff));
    }
    if (info.hasPeek) {
        line(TextFormat("peek: %.1f, %.1f", info.peek.x, info.peek.z), ColorHex(0x8affb0));
    }
    if (info.hasFlank) {
        line(TextFormat("flank: %.1f, %.1f", info.flank.x, info.flank.z), ColorHex(0xe7a0ff));
    }
    if (info.destination.x != 0.0f || info.destination.z != 0.0f) {
        line(TextFormat("dest: %.1f, %.1f", info.destination.x, info.destination.z));
    }
    line(TextFormat("shield: %.0f / %.0f", shield, maxShield));
}
