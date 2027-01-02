#include "rpg/RepairBaySystem.hpp"

#include "core/Input.hpp"

#include <algorithm>
#include <cmath>

#include "math/Geom.hpp"
#include "player/CameraController.hpp"
#include "player/PlayerRobot.hpp"
#include "ui/ScrapIcon.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/LightingSystem.hpp"

namespace {
// 2D UI palette matching the mech tactical HUD.
constexpr Color kBackdrop{8, 11, 16, 195};
constexpr Color kPanelBg{13, 18, 27, 244};
constexpr Color kDamagedBorder{242, 112, 68, 225};
constexpr Color kDamagedTitle{255, 128, 86, 250};
constexpr Color kHazardStripe{235, 152, 48, 220};
constexpr Color kRepairBorder{104, 238, 212, 220};
constexpr Color kRepairTitle{128, 244, 222, 250};
constexpr Color kSubText{172, 188, 206, 215};
constexpr Color kBodyText{230, 238, 245, 242};
constexpr Color kMutedText{132, 146, 164, 185};
constexpr Color kBtnBg{22, 31, 44, 238};
constexpr Color kBtnBorder{140, 228, 245, 130};
constexpr Color kBtnHoverBg{46, 118, 156, 125};
constexpr Color kBtnHoverBorder{145, 242, 255, 240};
constexpr Color kBtnRepairBg{34, 72, 64, 238};
constexpr Color kBtnRepairHover{48, 122, 102, 242};
constexpr Color kBtnRepairBorder{98, 235, 188, 220};
constexpr Color kBtnDisabledBg{20, 24, 32, 195};
constexpr Color kBtnDisabledBorder{95, 104, 118, 90};
constexpr Color kBtnExitHoverBg{168, 56, 54, 120};
constexpr Color kBtnExitHoverBorder{255, 118, 108, 230};
constexpr Color kCostGold{242, 186, 94, 250};
constexpr Color kCostShort{246, 98, 88, 245};
constexpr Color kHealthyGreen{102, 226, 164, 240};
constexpr Color kWarnAmber{244, 182, 74, 245};
constexpr Color kCriticalRed{248, 88, 82, 245};
constexpr Color kTrackBg{9, 13, 20, 225};
constexpr Color kCardBg{19, 26, 38, 228};

// 3D material palette for repair bays.
constexpr Color kDeckConcrete = ColorHex(0x6d747d);
constexpr Color kDeckTrim = ColorHex(0x3a424d);
constexpr Color kFrameSteel = ColorHex(0x4c5868);
constexpr Color kArmorSteel = ColorHex(0x7c8b9c);
constexpr Color kHazardYellow = ColorHex(0xdca030);
constexpr Color kWeldArmYellow = ColorHex(0xd48e2a);
constexpr Color kPanelDark = ColorHex(0x242c36);
constexpr Color kScorchChar = ColorHex(0x242120);
constexpr Color kRustMetal = ColorHex(0x6c4c3a);
constexpr Color kRubbleGrey = ColorHex(0x5a5652);
constexpr Color kCyanGlow = ColorHex(0x52f2dc);
constexpr Color kEmeraldGlow = ColorHex(0x48e89a);
constexpr Color kDamageRedGlow = ColorHex(0xff4a36);
constexpr Color kDamageAmberGlow = ColorHex(0xff9a2e);

constexpr const char* kPartLabels[static_cast<int>(RobotPart::Count)] = {
    "TORSO", "HEAD", "LEFT ARM", "RIGHT ARM", "LEFT LEG", "RIGHT LEG",
};

void drawCenteredText(const char* text, const Rectangle& rect, int fontSize, Color color) {
    const int w = MeasureText(text, fontSize);
    DrawText(text,
             static_cast<int>(rect.x + (rect.width - static_cast<float>(w)) * 0.5f),
             static_cast<int>(rect.y + (rect.height - static_cast<float>(fontSize)) * 0.5f),
             fontSize, color);
}

bool isHovered(const Rectangle& rect) {
    return CheckCollisionPointRec(GetMousePosition(), rect);
}

float wrapAngle(float a) {
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}

float lerpAngle(float from, float to, float t) {
    return from + wrapAngle(to - from) * t;
}
}  // namespace

void RepairBaySystem::configure(const std::vector<RepairBaySpec>& specs,
                                LightingSystem* lighting) {
    clearLights(lighting);
    bays_.clear();
    uiMode_ = UiMode::None;
    activeBayIndex_ = -1;
    cycleState_ = CycleState::Idle;
    cycleTimer_ = 0.0f;
    draggingSlider_ = false;
    pendingToast_.clear();

    bays_.reserve(specs.size());
    for (const RepairBaySpec& spec : specs) {
        Bay bay;
        bay.position = spec.position;
        bay.yaw = spec.yaw;
        bay.damaged = spec.initiallyDamaged;
        bay.name = spec.name ? spec.name : "Repair Bay";
        syncBayLights(bay, lighting);
        bays_.push_back(std::move(bay));
    }
}

void RepairBaySystem::clearLights(LightingSystem* lighting) {
    if (lighting) {
        for (Bay& bay : bays_) {
            for (int& id : bay.lightIds) {
                if (id >= 0) {
                    lighting->unregisterPointLight(id);
                    id = -1;
                }
            }
        }
    }
}

void RepairBaySystem::syncBayLights(Bay& bay, LightingSystem* lighting) {
    if (!lighting) return;
    for (int& id : bay.lightIds) {
        if (id >= 0) {
            lighting->unregisterPointLight(id);
            id = -1;
        }
    }

    const Vector3 overheadPos{bay.position.x, bay.position.y + kPortalClearH - 0.55f,
                              bay.position.z};
    const Vector3 beaconPos{bay.position.x, bay.position.y + kOuterHeight + 0.95f,
                            bay.position.z};
    const uint32_t seed = static_cast<uint32_t>(
        std::fabs(bay.position.x * 31.0f + bay.position.z * 17.0f));

    if (bay.damaged) {
        // Damaged bay: dim sputtering amber-red hazard illumination.
        bay.lightIds[0] = lighting->registerPointLight(
            overheadPos, Vector3{1.0f, 0.34f, 0.16f}, 1.55f, 22.0f,
            true, seed + 7u, true);
        bay.lightIds[1] = lighting->registerPointLight(
            beaconPos, Vector3{1.0f, 0.52f, 0.14f}, 1.25f, 24.0f,
            true, seed + 29u, true);
    } else {
        // Operational bay: crisp steady emerald-cyan diagnostic glow.
        bay.lightIds[0] = lighting->registerPointLight(
            overheadPos, Vector3{0.34f, 0.96f, 0.86f}, 2.85f, 30.0f,
            false, 0u, true);
        bay.lightIds[1] = lighting->registerPointLight(
            beaconPos, Vector3{0.28f, 0.92f, 0.62f}, 1.65f, 32.0f,
            false, 0u, true);
    }
}

Vector3 RepairBaySystem::worldToBayLocal(const Bay& bay, const Vector3& world) const {
    const Vector3 delta = Vector3Subtract(world, bay.position);
    const Vector3 fwd = bayForward(bay.yaw);
    const Vector3 right = bayRight(bay.yaw);
    return Vector3{
        delta.x * right.x + delta.z * right.z,
        delta.y,
        delta.x * fwd.x + delta.z * fwd.z,
    };
}

Vector3 RepairBaySystem::bayLocalToWorld(const Bay& bay, const Vector3& local) const {
    const Vector3 fwd = bayForward(bay.yaw);
    const Vector3 right = bayRight(bay.yaw);
    return Vector3{
        bay.position.x + right.x * local.x + fwd.x * local.z,
        bay.position.y + local.y,
        bay.position.z + right.z * local.x + fwd.z * local.z,
    };
}

bool RepairBaySystem::isInsideBay(const Bay& bay, const Vector3& worldPos,
                                  float marginX, float marginZ) const {
    const Vector3 local = worldToBayLocal(bay, worldPos);
    return std::fabs(local.y) <= 2.4f &&
           std::fabs(local.x) <= kInteriorHalfW + marginX &&
           std::fabs(local.z) <= kHalfLength + marginZ;
}

int RepairBaySystem::findBestBay(const Vector3& playerPos, bool* outInside) const {
    if (outInside) *outInside = false;
    int bestIdx = -1;
    float bestDistSq = 1e9f;
    bool bestInside = false;

    for (size_t i = 0; i < bays_.size(); ++i) {
        const Bay& bay = bays_[i];
        const Vector3 local = worldToBayLocal(bay, playerPos);
        if (std::fabs(local.y) > 3.2f) continue;

        const bool inside = std::fabs(local.x) <= kInteriorHalfW + 0.25f &&
                            std::fabs(local.z) <= kHalfLength + 0.45f;
        const float dx = std::max(0.0f, std::fabs(local.x) - kOuterHalfW);
        const float dz = std::max(0.0f, std::fabs(local.z) - kHalfLength);
        const float edgeDistSq = dx * dx + dz * dz;
        const float maxRange = bay.damaged ? kInteractRange : 3.2f;
        if (!inside && edgeDistSq > maxRange * maxRange) continue;

        if (inside && !bestInside) {
            bestIdx = static_cast<int>(i);
            bestDistSq = edgeDistSq;
            bestInside = true;
        } else if (inside == bestInside && edgeDistSq < bestDistSq) {
            bestIdx = static_cast<int>(i);
            bestDistSq = edgeDistSq;
            bestInside = inside;
        }
    }

    if (outInside) *outInside = bestInside;
    return bestIdx;
}

RepairBaySystem::RepairBreakdown RepairBaySystem::evaluateRepair(const PlayerRobot& player) {
    RepairBreakdown out;
    for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
        const RobotPart part = static_cast<RobotPart>(i);
        const PartVitals& v = player.parts[i];
        const bool isLimb = (part == RobotPart::ArmL || part == RobotPart::ArmR ||
                             part == RobotPart::LegL || part == RobotPart::LegR);
        const bool destroyed = v.destroyed || (v.max > 1e-3f && v.health <= 1e-3f);

        float damageFrac = 0.0f;
        float cost = 0.0f;
        if (destroyed && isLimb) {
            // Destroyed arm or leg costs exactly 5.0 tons of scrap metal to replace.
            damageFrac = 1.0f;
            cost = kDestroyedLimbCostTons;
            out.hasDestroyedLimb = true;
        } else if (v.max > 1e-3f) {
            damageFrac = std::clamp(1.0f - (v.health / v.max), 0.0f, 1.0f);
            // Partially damaged sections scale linearly at 2.0t per 100% damage:
            //   50% damaged -> 1.0 ton
            //   25% damaged -> 0.5 tons
            cost = kPartialSectionFullCostTons * damageFrac;
        }

        if (damageFrac > 1e-4f) {
            ++out.damagedPartCount;
        }
        out.partDestroyed[i] = destroyed;
        out.partDamageFrac[i] = damageFrac;
        out.partFullCostTons[i] = cost;
        out.fullCostTons += cost;
    }

    out.needsRepair = out.fullCostTons > 1e-4f;
    return out;
}

void RepairBaySystem::collide(Vector3& pos, float radius, float bodyTop) const {
    for (const Bay& bay : bays_) {
        if (pos.y > bay.position.y + kOuterHeight + 0.5f) continue;
        if (pos.y + bodyTop < bay.position.y - 0.5f) continue;

        Vector3 local = worldToBayLocal(bay, pos);
        // Only collide with the bay's two side walls (local X in [+/-kInteriorHalfW .. +/-kOuterHalfW],
        // local Z in [-kHalfLength .. +kHalfLength]). Both ends (+/-Z) remain completely open!
        const float zMin = -kHalfLength - radius;
        const float zMax = kHalfLength + radius;
        if (local.z < zMin || local.z > zMax) continue;

        for (int side = -1; side <= 1; side += 2) {
            const float wxMin = side > 0 ? kInteriorHalfW : -kOuterHalfW;
            const float wxMax = side > 0 ? kOuterHalfW : -kInteriorHalfW;
            const float wzMin = -kHalfLength;
            const float wzMax = kHalfLength;

            const float cx = std::clamp(local.x, wxMin, wxMax);
            const float cz = std::clamp(local.z, wzMin, wzMax);
            const float dx = local.x - cx;
            const float dz = local.z - cz;
            const float distSq = dx * dx + dz * dz;
            if (distSq >= radius * radius) continue;

            if (distSq > 1e-8f) {
                const float dist = std::sqrt(distSq);
                const float push = radius - dist;
                local.x += (dx / dist) * push;
                local.z += (dz / dist) * push;
            } else {
                // Center inside wall box — push out nearest horizontal face.
                const float toLeft = std::fabs(local.x - wxMin);
                const float toRight = std::fabs(wxMax - local.x);
                const float toBack = std::fabs(local.z - wzMin);
                const float toFront = std::fabs(wzMax - local.z);
                const float m = std::min({toLeft, toRight, toBack, toFront});
                if (m == toLeft) local.x = wxMin - radius;
                else if (m == toRight) local.x = wxMax + radius;
                else if (m == toBack) local.z = wzMin - radius;
                else local.z = wzMax + radius;
            }

            const Vector3 pushed = bayLocalToWorld(bay, local);
            pos.x = pushed.x;
            pos.z = pushed.z;
        }
    }
}

void RepairBaySystem::update(float dt, PlayerRobot& player, CameraController& camera,
                             const Arena& arena, LightingSystem* /*lighting*/) {
    // 1. Track which portal side (+/-forward) the player approached each bay from.
    for (Bay& bay : bays_) {
        const Vector3 local = worldToBayLocal(bay, player.position);
        if (std::fabs(local.y) > 2.8f) continue;
        if (std::fabs(local.x) <= kOuterHalfW + 3.2f &&
            std::fabs(local.z) >= kHalfLength * 0.72f &&
            std::fabs(local.z) <= kHalfLength + 12.0f) {
            bay.lastApproachSign = (local.z >= 0.0f) ? 1.0f : -1.0f;
            bay.approachKnown = true;
        }
    }

    if (cycleState_ == CycleState::Idle || activeBayIndex_ < 0 ||
        activeBayIndex_ >= static_cast<int>(bays_.size())) {
        return;
    }

    const Bay& bay = bays_[static_cast<size_t>(activeBayIndex_)];
    const Vector3 fwd = bayForward(bay.yaw);
    const Vector3 exitDir = Vector3Scale(fwd, exitSign_);
    const float exitYaw = std::atan2(exitDir.x, exitDir.z);

    if (cycleState_ == CycleState::Repairing) {
        cycleTimer_ += dt;
        const float t = std::clamp(cycleTimer_ / kRepairCycleDuration, 0.0f, 1.0f);

        // Smoothly center the player robot inside the bay facing the opposite exit portal.
        const float alignRate = std::min(1.0f, dt * 6.5f);
        player.position.x += (bay.position.x - player.position.x) * alignRate;
        player.position.z += (bay.position.z - player.position.z) * alignRate;
        player.position.y = bay.position.y;
        player.yaw = lerpAngle(player.yaw, exitYaw, alignRate);
        player.rig.position = player.position;
        player.rig.yaw = player.yaw;
        player.rig.pelvisYaw = lerpAngle(player.rig.pelvisYaw, exitYaw, alignRate);
        player.rig.settleWalk(dt);
        player.rig.aimArms(0.0f, 0.0f);

        // Smoothly steer camera yaw toward the exit portal so the player sees out.
        camera.yaw = lerpAngle(camera.yaw, exitYaw, alignRate);

        // Interpolate sectional health smoothly over the 5-second repair cycle.
        for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
            PartVitals& cur = player.parts[i];
            const PartVitals& st = startParts_[i];
            const PartVitals& tgt = targetParts_[i];

            cur.health = st.health + (tgt.health - st.health) * t;
            if (st.destroyed && !tgt.destroyed && t >= 0.35f) {
                cur.destroyed = false;
                if (i == static_cast<int>(RobotPart::ArmL)) player.rig.armDestroyed[0] = false;
                if (i == static_cast<int>(RobotPart::ArmR)) player.rig.armDestroyed[1] = false;
                if (i == static_cast<int>(RobotPart::LegL)) player.rig.legDestroyed[0] = false;
                if (i == static_cast<int>(RobotPart::LegR)) player.rig.legDestroyed[1] = false;
            }
        }
        player.health = player.parts[static_cast<int>(RobotPart::Torso)].health;
        player.shield = startShield_ + (targetShield_ - startShield_) * t;

        if (cycleTimer_ >= kRepairCycleDuration) {
            // Finalize exact target values upon completion of the 5s cycle.
            for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
                player.parts[i] = targetParts_[i];
                if (!player.parts[i].destroyed) {
                    if (i == static_cast<int>(RobotPart::ArmL)) player.rig.armDestroyed[0] = false;
                    if (i == static_cast<int>(RobotPart::ArmR)) player.rig.armDestroyed[1] = false;
                    if (i == static_cast<int>(RobotPart::LegL)) player.rig.legDestroyed[0] = false;
                    if (i == static_cast<int>(RobotPart::LegR)) player.rig.legDestroyed[1] = false;
                }
            }
            player.health = player.parts[static_cast<int>(RobotPart::Torso)].health;
            player.shield = targetShield_;

            // Transition to automatic walk-out through the opposite portal!
            cycleState_ = CycleState::WalkingOut;
            walkOutPhase_ = 0.0f;
            walkOutTimer_ = 0.0f;
            pendingToast_ = "REPAIR COMPLETE";
        }
        return;
    }

    if (cycleState_ == CycleState::WalkingOut) {
        walkOutTimer_ += dt;
        const float prevX = player.position.x;
        const float prevZ = player.position.z;
        const float walkSpeed = kRobotBaseSpeed * 0.65f;
        player.position.x += exitDir.x * walkSpeed * dt;
        player.position.z += exitDir.z * walkSpeed * dt;
        (void)arena.collide(player.position, kRobotRadius);
        collide(player.position, kRobotRadius);
        player.position.y = bay.position.y;

        const float distXZ =
            std::hypot(player.position.x - prevX, player.position.z - prevZ);
        player.yaw = exitYaw;
        player.rig.position = player.position;
        player.rig.yaw = exitYaw;
        player.rig.pelvisYaw = exitYaw;
        if (distXZ > 1.0e-4f && dt > 0.0f) {
            const float strideScale =
                RobotRig::walkStrideScale(distXZ / dt, player.rig.build().speed);
            walkOutPhase_ +=
                player.rig.walkPhaseDelta(distXZ, 0.0f, 1.0f, 0.0f, strideScale);
            player.rig.poseWalk(walkOutPhase_, dt, 0.0f, 1.0f, 0.0f, strideScale);
        } else {
            player.rig.settleWalk(dt);
        }
        player.rig.aimArms(0.0f, 0.0f);
        camera.yaw = lerpAngle(camera.yaw, exitYaw, std::min(1.0f, dt * 8.0f));

        const Vector3 local = worldToBayLocal(bay, player.position);
        const float progressOut = local.z * exitSign_;
        if (progressOut >= kHalfLength + 2.8f || walkOutTimer_ >= 4.0f) {
            player.rig.settleWalk(0.25f);
            cycleState_ = CycleState::Idle;
            activeBayIndex_ = -1;
        }
    }
}

RepairBaySystem::PromptInfo RepairBaySystem::queryPrompt(const Vector3& playerPos) const {
    PromptInfo info;
    if (uiMode_ != UiMode::None || cycleState_ != CycleState::Idle) return info;

    bool inside = false;
    const int idx = findBestBay(playerPos, &inside);
    if (idx < 0) return info;

    const Bay& bay = bays_[static_cast<size_t>(idx)];
    info.visible = true;
    info.bayIndex = idx;
    info.bayDamaged = bay.damaged;
    info.insideBay = inside;

    if (bay.damaged) {
        info.text = "[E] INSPECT DAMAGED REPAIR BAY";
    } else if (inside) {
        info.text = "[E] ACTIVATE REPAIR BAY";
    } else {
        info.text = "WALK INSIDE REPAIR BAY & PRESS [E]";
    }
    return info;
}

bool RepairBaySystem::tryInteract(const PlayerRobot& player, const Inventory& inventory) {
    if (cycleState_ != CycleState::Idle) return false;
    if (uiMode_ != UiMode::None) {
        closeModal();
        return true;
    }

    bool inside = false;
    const int idx = findBestBay(player.position, &inside);
    if (idx < 0) return false;

    const Bay& bay = bays_[static_cast<size_t>(idx)];
    if (bay.damaged) {
        activeBayIndex_ = idx;
        uiMode_ = UiMode::DamagedModal;
        draggingSlider_ = false;
        return true;
    }

    if (!inside) {
        pendingToast_ = "STEP INSIDE REPAIR BAY TO BEGIN REPAIR";
        return false;
    }

    activeBayIndex_ = idx;
    uiMode_ = UiMode::RepairModal;
    draggingSlider_ = false;

    // Default slider to 100% if affordable (or maximum affordable % otherwise).
    const RepairBreakdown br = evaluateRepair(player);
    const float carried = inventory.effectiveScrapValueTons();
    if (!br.needsRepair || carried >= br.fullCostTons - 1e-3f) {
        sliderFrac_ = 1.0f;
    } else if (br.fullCostTons > 1e-4f) {
        sliderFrac_ = std::clamp(carried / br.fullCostTons, 0.0f, 1.0f);
    } else {
        sliderFrac_ = 1.0f;
    }
    return true;
}

void RepairBaySystem::closeModal() {
    uiMode_ = UiMode::None;
    draggingSlider_ = false;
    if (cycleState_ == CycleState::Idle) {
        activeBayIndex_ = -1;
    }
}

bool RepairBaySystem::repairDamagedBay(int bayIndex, Inventory& inventory,
                                       LightingSystem* lighting) {
    if (bayIndex < 0 || bayIndex >= static_cast<int>(bays_.size())) return false;
    Bay& bay = bays_[static_cast<size_t>(bayIndex)];
    if (!bay.damaged) return false;

    const float carried = inventory.effectiveScrapValueTons();
    if (carried + 1e-3f < kFacilityRepairCostTons) {
        pendingToast_ = TextFormat("INSUFFICIENT SCRAP / STEEL (NEED %.1ft SCRAP EQ)",
                                   kFacilityRepairCostTons);
        return false;
    }

    const float spent = inventory.spendScrapEquivalent(kFacilityRepairCostTons);
    if (spent + 1e-3f < kFacilityRepairCostTons) {
        return false;
    }

    bay.damaged = false;
    syncBayLights(bay, lighting);
    uiMode_ = UiMode::None;
    draggingSlider_ = false;
    activeBayIndex_ = -1;
    pendingToast_ = "REPAIR FACILITY RESTORED";
    return true;
}

bool RepairBaySystem::startRobotRepair(int bayIndex, float sliderFrac, PlayerRobot& player,
                                       Inventory& inventory) {
    if (bayIndex < 0 || bayIndex >= static_cast<int>(bays_.size())) return false;
    Bay& bay = bays_[static_cast<size_t>(bayIndex)];
    if (bay.damaged) return false;

    const float frac = std::clamp(sliderFrac, 0.0f, 1.0f);
    if (frac <= 1e-4f) return false;

    const RepairBreakdown br = evaluateRepair(player);
    const bool allowDiagnostic = (!br.needsRepair && bay.position.y < -1.0f);
    if (!br.needsRepair && !allowDiagnostic) {
        pendingToast_ = "ROBOT ALREADY AT FULL INTEGRITY";
        return false;
    }

    const float cost = br.needsRepair ? (br.fullCostTons * frac) : 0.0f;
    const float carried = inventory.effectiveScrapValueTons();
    if (carried + 1e-3f < cost) {
        pendingToast_ = "INSUFFICIENT SCRAP / STEEL";
        return false;
    }

    if (cost > 1e-4f) {
        inventory.spendScrapEquivalent(cost);
    }

    // Determine opposite-side exit direction:
    // If we saw the player approach from side `lastApproachSign`, exit out `-lastApproachSign`.
    // Fallback if player spawned inside: exit straight ahead of player's facing direction!
    if (bay.approachKnown) {
        exitSign_ = -bay.lastApproachSign;
    } else {
        const Vector3 fwd = bayForward(bay.yaw);
        const Vector3 playerFwd{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
        const float dot = playerFwd.x * fwd.x + playerFwd.z * fwd.z;
        exitSign_ = (dot >= 0.0f) ? 1.0f : -1.0f;
    }

    // Snapshot start and target vitals for the 5-second repair cycle.
    for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
        startParts_[i] = player.parts[i];
        targetParts_[i] = player.parts[i];
        const PartVitals& st = startParts_[i];
        if (st.destroyed) {
            // Replacing a destroyed limb restores it proportionally (100% at full slider).
            targetParts_[i].destroyed = false;
            targetParts_[i].health = std::max(st.max * 0.15f, st.max * frac);
        } else {
            const float missing = std::max(0.0f, st.max - st.health);
            targetParts_[i].health = std::min(st.max, st.health + missing * frac);
        }
    }
    startShield_ = player.shield;
    targetShield_ = std::min(player.maxShield,
                             player.shield + (player.maxShield - player.shield) * frac);

    activeBayIndex_ = bayIndex;
    repairFracApplied_ = frac;
    cycleState_ = CycleState::Repairing;
    cycleTimer_ = 0.0f;
    uiMode_ = UiMode::None;
    draggingSlider_ = false;
    return true;
}

void RepairBaySystem::updateUi(PlayerRobot& player, Inventory& inventory,
                               LightingSystem* lighting) {
    if (uiMode_ == UiMode::None) return;

    if (InputManager::uiBackPressed()) {
        closeModal();
        return;
    }

    const float cx = static_cast<float>(GetScreenWidth()) * 0.5f;
    const float cy = static_cast<float>(GetScreenHeight()) * 0.5f;

    if (uiMode_ == UiMode::DamagedModal) {
        constexpr float kPanelW = 436.0f;
        constexpr float kPanelH = 264.0f;
        const float px = cx - kPanelW * 0.5f;
        const float py = cy - kPanelH * 0.5f;

        // Two buttons stacked vertically (one on top of the other):
        //   Top:    [ Repair ]   [Icon] 5.0t
        //   Bottom: [ Exit   ]
        constexpr float kBtnW = 196.0f;
        constexpr float kBtnH = 44.0f;
        const float btnX = px + 44.0f;
        const Rectangle repairBtn{btnX, py + 118.0f, kBtnW, kBtnH};
        const Rectangle exitBtn{btnX, py + 176.0f, kBtnW, kBtnH};

        if (InputManager::uiConfirmReleased()) {
            if (isHovered(repairBtn)) {
                repairDamagedBay(activeBayIndex_, inventory, lighting);
                return;
            }
            if (isHovered(exitBtn)) {
                closeModal();
                return;
            }
        }
        return;
    }

    if (uiMode_ == UiMode::RepairModal) {
        constexpr float kPanelW = 500.0f;
        constexpr float kPanelH = 422.0f;
        const float px = cx - kPanelW * 0.5f;
        const float py = cy - kPanelH * 0.5f;

        // Interactive 0-100% slider bar.
        const Rectangle track{px + 28.0f, py + 266.0f, kPanelW - 56.0f, 12.0f};
        const Rectangle hitTrack{track.x - 10.0f, track.y - 14.0f,
                                 track.width + 20.0f, track.height + 28.0f};

        const Vector2 mouse = GetMousePosition();
        if (InputManager::uiConfirmPressed() && CheckCollisionPointRec(mouse, hitTrack)) {
            draggingSlider_ = true;
        }
        if (InputManager::uiConfirmReleased()) {
            draggingSlider_ = false;
        }
        if (draggingSlider_ && InputManager::uiConfirmDown()) {
            const float raw = (mouse.x - track.x) / std::max(1.0f, track.width);
            sliderFrac_ = std::round(std::clamp(raw, 0.0f, 1.0f) * 100.0f) / 100.0f;
        }

        const Rectangle acceptBtn{px + 28.0f, py + kPanelH - 64.0f, 212.0f, 44.0f};
        const Rectangle exitBtn{px + kPanelW - 28.0f - 212.0f, py + kPanelH - 64.0f,
                                212.0f, 44.0f};

        if (InputManager::uiConfirmReleased()) {
            if (isHovered(acceptBtn)) {
                startRobotRepair(activeBayIndex_, sliderFrac_, player, inventory);
                return;
            }
            if (isHovered(exitBtn)) {
                closeModal();
                return;
            }
        }
    }
}

void RepairBaySystem::drawDamagedModal(const Inventory& inventory) const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float cx = sw * 0.5f;
    const float cy = sh * 0.5f;

    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), kBackdrop);

    constexpr float kPanelW = 436.0f;
    constexpr float kPanelH = 264.0f;
    const float px = cx - kPanelW * 0.5f;
    const float py = cy - kPanelH * 0.5f;
    const Rectangle panel{px, py, kPanelW, kPanelH};

    DrawRectangleRec(panel, kPanelBg);
    DrawRectangleLinesEx(panel, 2.0f, kDamagedBorder);

    // Top hazard accent bar.
    DrawRectangleRec(Rectangle{px + 2.0f, py + 2.0f, kPanelW - 4.0f, 7.0f}, kHazardStripe);

    // Title: "REPAIR FACILITY DAMAGED"
    const Rectangle titleRect{px + 16.0f, py + 26.0f, kPanelW - 32.0f, 34.0f};
    drawCenteredText("REPAIR FACILITY DAMAGED", titleRect, 24, kDamagedTitle);

    const Rectangle subRect{px + 20.0f, py + 64.0f, kPanelW - 40.0f, 28.0f};
    drawCenteredText("Facility inoperable - rebuild bay to enable robot repairs.",
                     subRect, 13, kSubText);

    DrawLineEx(Vector2{px + 24.0f, py + 100.0f},
               Vector2{px + kPanelW - 24.0f, py + 100.0f}, 1.0f, Fade(kDamagedBorder, 0.45f));

    // Stacked buttons (one on top of the other): Repair on top, Exit below.
    constexpr float kBtnW = 196.0f;
    constexpr float kBtnH = 44.0f;
    const float btnX = px + 44.0f;
    const Rectangle repairBtn{btnX, py + 118.0f, kBtnW, kBtnH};
    const Rectangle exitBtn{btnX, py + 176.0f, kBtnW, kBtnH};

    const float carried = inventory.effectiveScrapValueTons();
    const bool canAfford = carried + 1e-3f >= kFacilityRepairCostTons;

    // 1. Repair button
    const bool repairHov = isHovered(repairBtn);
    DrawRectangleRec(repairBtn, canAfford ? (repairHov ? kBtnRepairHover : kBtnRepairBg)
                                          : kBtnDisabledBg);
    DrawRectangleLinesEx(repairBtn, 1.5f,
                         canAfford ? kBtnRepairBorder : kBtnDisabledBorder);
    drawCenteredText("REPAIR", repairBtn, 18, canAfford ? kBodyText : kMutedText);

    // Cost badge right next to the Repair button: [Scrap Metal Icon] 5.0t
    const Rectangle costBox{repairBtn.x + repairBtn.width + 14.0f, repairBtn.y,
                            138.0f, repairBtn.height};
    DrawRectangleRec(costBox, kCardBg);
    DrawRectangleLinesEx(costBox, 1.0f,
                         canAfford ? Fade(kCostGold, 0.72f) : Fade(kCostShort, 0.72f));
    ui::drawScrapMetalIcon(costBox.x + 12.0f, costBox.y + 8.0f, 28.0f,
                           canAfford ? WHITE : Color{255, 165, 165, 220});
    const char* costStr = TextFormat("%.1f TONS", kFacilityRepairCostTons);
    DrawText(costStr, static_cast<int>(costBox.x + 48.0f),
             static_cast<int>(costBox.y + 14.0f), 15,
             canAfford ? kCostGold : kCostShort);

    // 2. Exit button directly underneath Repair
    const bool exitHov = isHovered(exitBtn);
    DrawRectangleRec(exitBtn, exitHov ? kBtnExitHoverBg : kBtnBg);
    DrawRectangleLinesEx(exitBtn, 1.5f, exitHov ? kBtnExitHoverBorder : kBtnBorder);
    drawCenteredText("EXIT", exitBtn, 18, kBodyText);

    // Carried balance pill next to Exit so the player sees their current stock.
    const Rectangle cargoBox{exitBtn.x + exitBtn.width + 14.0f, exitBtn.y,
                             138.0f, exitBtn.height};
    DrawRectangleRec(cargoBox, Fade(kCardBg, 0.78f));
    DrawRectangleLinesEx(cargoBox, 1.0f, Fade(kBtnBorder, 0.35f));
    ui::drawScrapMetalIcon(cargoBox.x + 12.0f, cargoBox.y + 10.0f, 22.0f);
    DrawText("HAVE", static_cast<int>(cargoBox.x + 42.0f),
             static_cast<int>(cargoBox.y + 7.0f), 10, kMutedText);
    DrawText(TextFormat("%.1ft", carried), static_cast<int>(cargoBox.x + 42.0f),
             static_cast<int>(cargoBox.y + 20.0f), 14,
             canAfford ? kHealthyGreen : kCostShort);

    // Footer hint.
    const Rectangle foot{px + 20.0f, py + kPanelH - 28.0f, kPanelW - 40.0f, 20.0f};
    drawCenteredText("[ESC] CANCEL", foot, 11, kMutedText);
}

void RepairBaySystem::drawRepairModal(const PlayerRobot& player,
                                      const Inventory& inventory) const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float cx = sw * 0.5f;
    const float cy = sh * 0.5f;

    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), kBackdrop);

    constexpr float kPanelW = 500.0f;
    constexpr float kPanelH = 422.0f;
    const float px = cx - kPanelW * 0.5f;
    const float py = cy - kPanelH * 0.5f;
    const Rectangle panel{px, py, kPanelW, kPanelH};

    DrawRectangleRec(panel, kPanelBg);
    DrawRectangleLinesEx(panel, 2.0f, kRepairBorder);
    DrawRectangleRec(Rectangle{px + 2.0f, py + 2.0f, kPanelW - 4.0f, 6.0f}, kRepairBorder);

    drawCenteredText("ROBOT REPAIR BAY",
                     Rectangle{px + 16.0f, py + 18.0f, kPanelW - 32.0f, 30.0f},
                     22, kRepairTitle);
    drawCenteredText("5-second automated repair cycle - adjust repair amount below",
                     Rectangle{px + 16.0f, py + 48.0f, kPanelW - 32.0f, 20.0f},
                     12, kSubText);

    const RepairBreakdown br = evaluateRepair(player);
    const float carried = inventory.effectiveScrapValueTons();
    const float selectedCost = br.fullCostTons * sliderFrac_;
    const bool canAfford = br.needsRepair && sliderFrac_ > 1e-4f &&
                           (carried + 1e-3f >= selectedCost);

    // 6-part sectional diagnostic cards (2 cols x 3 rows).
    const float gridX = px + 24.0f;
    const float gridY = py + 78.0f;
    constexpr float kGapX = 12.0f;
    constexpr float kGapY = 8.0f;
    const float cardW = (kPanelW - 48.0f - kGapX) * 0.5f;
    constexpr float kCardH = 44.0f;

    for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
        const int col = i % 2;
        const int row = i / 2;
        const float cxCard = gridX + static_cast<float>(col) * (cardW + kGapX);
        const float cyCard = gridY + static_cast<float>(row) * (kCardH + kGapY);
        const Rectangle card{cxCard, cyCard, cardW, kCardH};

        const bool dest = br.partDestroyed[i];
        const float dmgPct = br.partDamageFrac[i] * 100.0f;
        const float partCost = br.partFullCostTons[i] * sliderFrac_;
        const Color statusCol = dest ? kCriticalRed
                                     : (dmgPct > 1.0f ? kWarnAmber : kHealthyGreen);

        DrawRectangleRec(card, kCardBg);
        DrawRectangleLinesEx(card, 1.0f, Fade(statusCol, 0.55f));

        DrawText(kPartLabels[i], static_cast<int>(cxCard + 10.0f),
                 static_cast<int>(cyCard + 7.0f), 12, kBodyText);

        const char* statusTxt = dest
            ? "DESTROYED"
            : (dmgPct > 0.5f ? TextFormat("%.0f%% DMG", dmgPct) : "100% OK");
        DrawText(statusTxt, static_cast<int>(cxCard + 10.0f),
                 static_cast<int>(cyCard + 23.0f), 12, statusCol);

        // Individual part scrap cost with Scrap Metal Icon.
        if (br.partFullCostTons[i] > 1e-4f) {
            const char* cTxt = TextFormat("%.2ft", partCost);
            const int cw = MeasureText(cTxt, 13);
            DrawText(cTxt, static_cast<int>(cxCard + cardW - 10.0f - cw),
                     static_cast<int>(cyCard + 15.0f), 13, kCostGold);
            ui::drawScrapMetalIcon(cxCard + cardW - 14.0f - cw - 20.0f,
                                   cyCard + 12.0f, 18.0f);
        }
    }

    // 0% - 100% Interactive Slider.
    const float sliderLabelY = py + 240.0f;
    DrawText("REPAIR AMOUNT", static_cast<int>(px + 28.0f),
             static_cast<int>(sliderLabelY), 13, kSubText);
    const char* pctTxt = TextFormat("%d%%", static_cast<int>(std::round(sliderFrac_ * 100.0f)));
    const int pctW = MeasureText(pctTxt, 16);
    DrawText(pctTxt, static_cast<int>(px + kPanelW - 28.0f - pctW),
             static_cast<int>(sliderLabelY - 2.0f), 16, kRepairTitle);

    const Rectangle track{px + 28.0f, py + 266.0f, kPanelW - 56.0f, 12.0f};
    DrawRectangleRec(track, kTrackBg);
    DrawRectangleLinesEx(track, 1.0f, Fade(kRepairBorder, 0.55f));
    if (sliderFrac_ > 0.005f) {
        DrawRectangleRec(Rectangle{track.x + 1.0f, track.y + 1.0f,
                                   (track.width - 2.0f) * sliderFrac_,
                                   track.height - 2.0f},
                         canAfford ? kHealthyGreen : kCostShort);
    }

    // Slider ticks (0%, 25%, 50%, 75%, 100%).
    for (int t = 0; t <= 4; ++t) {
        const float tx = track.x + track.width * (static_cast<float>(t) * 0.25f);
        DrawLineEx(Vector2{tx, track.y + track.height + 2.0f},
                   Vector2{tx, track.y + track.height + 7.0f}, 1.0f, kMutedText);
        const char* lbl = TextFormat("%d%%", t * 25);
        const int lw = MeasureText(lbl, 10);
        DrawText(lbl, static_cast<int>(tx - static_cast<float>(lw) * 0.5f),
                 static_cast<int>(track.y + track.height + 9.0f), 10, kMutedText);
    }

    // Slider handle knob.
    const float knobX = track.x + track.width * sliderFrac_;
    const Rectangle knob{knobX - 9.0f, track.y - 6.0f, 18.0f, track.height + 12.0f};
    DrawRectangleRec(knob, draggingSlider_ ? kRepairTitle : kBodyText);
    DrawRectangleLinesEx(knob, 1.5f, kPanelBg);

    // Total cost vs carried cargo strip (with Scrap Metal Icons).
    const Rectangle summaryBar{px + 28.0f, py + 306.0f, kPanelW - 56.0f, 38.0f};
    DrawRectangleRec(summaryBar, kCardBg);
    DrawRectangleLinesEx(summaryBar, 1.0f, Fade(kRepairBorder, 0.40f));

    DrawText("COST:", static_cast<int>(summaryBar.x + 12.0f),
             static_cast<int>(summaryBar.y + 12.0f), 13, kSubText);
    ui::drawScrapMetalIcon(summaryBar.x + 62.0f, summaryBar.y + 7.0f, 24.0f);
    DrawText(TextFormat("%.2ft", selectedCost),
             static_cast<int>(summaryBar.x + 92.0f),
             static_cast<int>(summaryBar.y + 10.0f), 16,
             (carried + 1e-3f >= selectedCost) ? kCostGold : kCostShort);

    const char* haveTxt = TextFormat("%.2ft", carried);
    const int haveW = MeasureText(haveTxt, 16);
    DrawText(haveTxt, static_cast<int>(summaryBar.x + summaryBar.width - 12.0f - haveW),
             static_cast<int>(summaryBar.y + 10.0f), 16,
             (carried + 1e-3f >= selectedCost) ? kHealthyGreen : kCostShort);
    ui::drawScrapMetalIcon(summaryBar.x + summaryBar.width - 16.0f - haveW - 26.0f,
                           summaryBar.y + 7.0f, 24.0f);
    const char* cargoLbl = "CARGO:";
    const int cargoLblW = MeasureText(cargoLbl, 13);
    DrawText(cargoLbl,
             static_cast<int>(summaryBar.x + summaryBar.width - 22.0f - haveW - 26.0f - cargoLblW),
             static_cast<int>(summaryBar.y + 12.0f), 13, kSubText);

    // Action buttons: ACCEPT REPAIR & EXIT.
    const Rectangle acceptBtn{px + 28.0f, py + kPanelH - 64.0f, 212.0f, 44.0f};
    const Rectangle exitBtn{px + kPanelW - 28.0f - 212.0f, py + kPanelH - 64.0f,
                            212.0f, 44.0f};

    const bool allowDiagnostic =
        (!br.needsRepair && activeBayIndex_ >= 0 &&
         static_cast<size_t>(activeBayIndex_) < bays_.size() &&
         bays_[static_cast<size_t>(activeBayIndex_)].position.y < -1.0f);
    const bool canAccept = canAfford || allowDiagnostic;
    const bool accHov = isHovered(acceptBtn);
    DrawRectangleRec(acceptBtn, canAccept ? (accHov ? kBtnRepairHover : kBtnRepairBg)
                                          : kBtnDisabledBg);
    DrawRectangleLinesEx(acceptBtn, 1.5f,
                         canAccept ? kBtnRepairBorder : kBtnDisabledBorder);
    drawCenteredText(br.needsRepair ? "ACCEPT REPAIR"
                                    : (allowDiagnostic ? "RUN DIAGNOSTIC" : "NO DAMAGE"),
                     acceptBtn, 16, canAccept ? kBodyText : kMutedText);

    const bool exHov = isHovered(exitBtn);
    DrawRectangleRec(exitBtn, exHov ? kBtnExitHoverBg : kBtnBg);
    DrawRectangleLinesEx(exitBtn, 1.5f, exHov ? kBtnExitHoverBorder : kBtnBorder);
    drawCenteredText("EXIT", exitBtn, 16, kBodyText);
}

void RepairBaySystem::drawUi(const PlayerRobot& player, const Inventory& inventory) const {
    if (uiMode_ == UiMode::DamagedModal) {
        drawDamagedModal(inventory);
        return;
    }
    if (uiMode_ == UiMode::RepairModal) {
        drawRepairModal(player, inventory);
        return;
    }

    // Active 5-second repair cycle progress banner.
    if (cycleState_ == CycleState::Repairing) {
        const float sw = static_cast<float>(GetScreenWidth());
        const float sh = static_cast<float>(GetScreenHeight());
        constexpr float kBarW = 360.0f;
        constexpr float kBarH = 56.0f;
        const Rectangle box{(sw - kBarW) * 0.5f, sh * 0.72f, kBarW, kBarH};
        DrawRectangleRec(box, kPanelBg);
        DrawRectangleLinesEx(box, 1.5f, kRepairBorder);

        const float pct = cycleProgress();
        const float remain = std::max(0.0f, kRepairCycleDuration - cycleTimer_);
        const char* hdr = TextFormat("REPAIRING ROBOT... %d%%  (%.1fs)",
                                     static_cast<int>(std::round(pct * 100.0f)), remain);
        drawCenteredText(hdr, Rectangle{box.x, box.y + 6.0f, box.width, 22.0f},
                         15, kRepairTitle);

        const Rectangle track{box.x + 16.0f, box.y + 34.0f, box.width - 32.0f, 12.0f};
        DrawRectangleRec(track, kTrackBg);
        DrawRectangleRec(Rectangle{track.x + 1.0f, track.y + 1.0f,
                                   (track.width - 2.0f) * pct, track.height - 2.0f},
                         kHealthyGreen);
    } else if (cycleState_ == CycleState::WalkingOut) {
        const float sw = static_cast<float>(GetScreenWidth());
        const float sh = static_cast<float>(GetScreenHeight());
        constexpr float kBarW = 320.0f;
        constexpr float kBarH = 38.0f;
        const Rectangle box{(sw - kBarW) * 0.5f, sh * 0.74f, kBarW, kBarH};
        DrawRectangleRec(box, kPanelBg);
        DrawRectangleLinesEx(box, 1.5f, kHealthyGreen);
        drawCenteredText("REPAIR COMPLETE - EXITING BAY", box, 15, kHealthyGreen);
    }
}

Vector3 RepairBaySystem::sideArmTipLocal(int side, float railZ, float mountY,
                                         float timeSec, bool activeRepair,
                                         float phaseOff) const {
    const float fSide = static_cast<float>(side);
    const float zSweep = activeRepair
                             ? std::sin(timeSec * 3.4f + phaseOff) * 1.15f
                             : std::sin(timeSec * 0.75f + phaseOff) * 0.22f;
    const float curZ = railZ + zSweep;
    // Idle: neatly folded clear of the central walkway (~1.95u from centerline).
    // Active repair: reaches smoothly inward around the player mech (~0.95u).
    const float tipX =
        fSide * (activeRepair
                     ? (0.98f + 0.24f * std::sin(timeSec * 5.2f + phaseOff * 1.3f))
                     : (kInteriorHalfW - 1.12f));
    const float tipY =
        activeRepair
            ? (2.15f + 0.95f * std::sin(timeSec * 4.1f + phaseOff * 1.7f))
            : (mountY - 0.65f + 0.12f * std::cos(timeSec * 1.1f + phaseOff));
    const float tipZ =
        curZ + (activeRepair ? (0.45f * std::cos(timeSec * 3.9f + phaseOff) -
                                (railZ > 0.0f ? 0.55f : -0.55f))
                             : (railZ > 0.0f ? -0.35f : 0.35f));
    return Vector3{tipX, tipY, tipZ};
}

void RepairBaySystem::drawSideRepairArm(const Bay& bay, const LightingSystem& lighting,
                                        int side, float railZ, float mountY, float timeSec,
                                        bool activeRepair, bool welderTool,
                                        float phaseOff) const {
    const float fSide = static_cast<float>(side);
    auto emit = [&](Vector3 localCenter, Vector3 size, Color color,
                    SurfaceKind surface = SurfaceKind::Metal,
                    bool emissive = false, float emissiveIntensity = 1.0f,
                    float pitch = 0.0f, float roll = 0.0f, float taper = 1.0f) {
        lighting.drawCube(bayLocalToWorld(bay, localCenter), size, color,
                          bay.yaw, emissive, emissiveIntensity, pitch, roll,
                          surface, taper);
    };
    auto emitSegment = [&](Vector3 localA, Vector3 localB, float width, float height,
                           Color color, SurfaceKind surface = SurfaceKind::Metal,
                           bool emissive = false, float emissiveIntensity = 1.0f,
                           float taper = 1.0f) {
        const Vector3 wA = bayLocalToWorld(bay, localA);
        const Vector3 wB = bayLocalToWorld(bay, localB);
        const Vector3 d = Vector3Subtract(wB, wA);
        const float len = Vector3Length(d);
        if (len < 1e-4f) return;
        const Vector3 mid = Vector3Scale(Vector3Add(wA, wB), 0.5f);
        const float segYaw = std::atan2(d.x, d.z);
        const float horiz = std::hypot(d.x, d.z);
        const float segPitch = std::atan2(-d.y, horiz);
        lighting.drawCube(mid, Vector3{width, height, len}, color,
                          segYaw, emissive, emissiveIntensity, segPitch, 0.0f,
                          surface, taper);
    };

    const float zSweep = activeRepair
                             ? std::sin(timeSec * 3.4f + phaseOff) * 1.15f
                             : std::sin(timeSec * 0.75f + phaseOff) * 0.22f;
    const float curZ = railZ + zSweep;
    const float wallX = fSide * kInteriorHalfW;

    // 1. Sliding rail carriage & heavy turret base bolted onto the interior wall track.
    emit(Vector3{wallX - fSide * 0.14f, mountY, curZ},
         Vector3{0.34f, 0.92f, 1.05f}, kPanelDark, SurfaceKind::Metal);
    emit(Vector3{wallX - fSide * 0.30f, mountY, curZ},
         Vector3{0.26f, 0.62f, 0.72f}, kFrameSteel, SurfaceKind::Metal);
    emit(Vector3{wallX - fSide * 0.16f, mountY + 0.50f, curZ},
         Vector3{0.20f, 0.10f, 0.65f}, activeRepair ? kEmeraldGlow : kHazardYellow,
         SurfaceKind::Default, activeRepair, activeRepair ? 1.35f : 1.0f);

    // 2. Articulated shoulder -> elbow -> wrist -> tool tip kinematics.
    const Vector3 pShoulder{wallX - fSide * 0.44f, mountY, curZ};
    const Vector3 pTip = sideArmTipLocal(side, railZ, mountY, timeSec, activeRepair, phaseOff);
    const Vector3 pWrist{
        pTip.x + fSide * 0.36f,
        pTip.y + (activeRepair ? 0.18f : 0.24f),
        pTip.z + (curZ - pTip.z) * 0.28f,
    };
    // High-arching articulated industrial elbow between shoulder and wrist.
    const Vector3 pElbow{
        (pShoulder.x + pWrist.x) * 0.5f + fSide * 0.28f,
        std::max(pShoulder.y, pWrist.y) + (activeRepair ? 0.78f : 0.96f),
        (pShoulder.z + pWrist.z) * 0.5f,
    };

    // Shoulder actuator drum.
    emit(pShoulder, Vector3{0.44f, 0.48f, 0.48f}, kWeldArmYellow, SurfaceKind::Metal);
    emit(Vector3{pShoulder.x, pShoulder.y, pShoulder.z},
         Vector3{0.52f, 0.26f, 0.26f}, kPanelDark, SurfaceKind::Metal);

    // Upper heavy boom + parallel hydraulic piston cylinder.
    emitSegment(pShoulder, pElbow, 0.28f, 0.32f, kWeldArmYellow, SurfaceKind::Metal);
    const Vector3 pPistonBase{pShoulder.x + fSide * 0.14f, pShoulder.y + 0.36f, pShoulder.z};
    const Vector3 pPistonMid{
        pShoulder.x + (pElbow.x - pShoulder.x) * 0.62f,
        pShoulder.y + (pElbow.y - pShoulder.y) * 0.62f + 0.22f,
        pShoulder.z + (pElbow.z - pShoulder.z) * 0.62f,
    };
    emitSegment(pPistonBase, pPistonMid, 0.12f, 0.12f, kArmorSteel, SurfaceKind::Metal);

    // Armored elbow servo housing + status indicator ring.
    emit(pElbow, Vector3{0.46f, 0.46f, 0.46f}, kFrameSteel, SurfaceKind::Metal);
    emit(Vector3{pElbow.x, pElbow.y + 0.25f, pElbow.z},
         Vector3{0.24f, 0.08f, 0.24f}, activeRepair ? kCyanGlow : kHazardYellow,
         SurfaceKind::Default, activeRepair, activeRepair ? 1.4f : 1.0f);

    // Articulated tapered forearm + side hydraulic rod.
    emitSegment(pElbow, pWrist, 0.22f, 0.24f, kArmorSteel, SurfaceKind::Metal,
                false, 1.0f, 0.86f);
    const Vector3 pForeRodA{pElbow.x, pElbow.y + 0.22f, pElbow.z};
    const Vector3 pForeRodB{
        pElbow.x + (pWrist.x - pElbow.x) * 0.72f,
        pElbow.y + (pWrist.y - pElbow.y) * 0.72f + 0.16f,
        pElbow.z + (pWrist.z - pElbow.z) * 0.72f,
    };
    emitSegment(pForeRodA, pForeRodB, 0.09f, 0.09f, kWeldArmYellow, SurfaceKind::Metal);

    // Wrist gimbal collar.
    emit(pWrist, Vector3{0.30f, 0.30f, 0.30f}, kPanelDark, SurfaceKind::Metal);

    // 3. Specialized end-effector tool head (Plasma Welder vs Hydraulic Manipulator Claw).
    if (welderTool) {
        // Plasma welder shroud + twin focusing prongs + glowing plasma emitter tip.
        emitSegment(pWrist, pTip, 0.20f, 0.20f, kFrameSteel, SurfaceKind::Metal,
                    false, 1.0f, 0.72f);
        emit(pTip, Vector3{0.15f, 0.15f, 0.15f},
             activeRepair ? kCyanGlow : kEmeraldGlow, SurfaceKind::Default, true,
             activeRepair ? 1.9f : 0.95f);
        // Twin focusing electrode prongs flanking the tip.
        for (const float oy : {-0.12f, 0.12f}) {
            const Vector3 prongA{pWrist.x, pWrist.y + oy, pWrist.z};
            const Vector3 prongB{pTip.x - fSide * 0.12f, pTip.y + oy * 0.6f, pTip.z};
            emitSegment(prongA, prongB, 0.06f, 0.06f, kHazardYellow, SurfaceKind::Metal);
        }
    } else {
        // Heavy hydraulic limb-assembly manipulator claw (twin angled pincer jaws).
        const Vector3 pPalm{
            (pWrist.x + pTip.x) * 0.5f,
            (pWrist.y + pTip.y) * 0.5f,
            (pWrist.z + pTip.z) * 0.5f,
        };
        emitSegment(pWrist, pPalm, 0.24f, 0.26f, kWeldArmYellow, SurfaceKind::Metal);
        const float jawOpen = activeRepair
                                  ? (0.14f + 0.08f * std::sin(timeSec * 6.5f + phaseOff))
                                  : 0.20f;
        for (const float jSign : {-1.0f, 1.0f}) {
            const Vector3 jawMid{pPalm.x - fSide * 0.18f, pPalm.y + jSign * jawOpen, pPalm.z};
            const Vector3 jawEnd{pTip.x - fSide * 0.14f, pTip.y + jSign * (jawOpen * 0.45f), pTip.z};
            emitSegment(pPalm, jawMid, 0.09f, 0.11f, kArmorSteel, SurfaceKind::Metal);
            emitSegment(jawMid, jawEnd, 0.08f, 0.09f, kPanelDark, SurfaceKind::Metal);
        }
        emit(pPalm, Vector3{0.12f, 0.12f, 0.18f}, kCyanGlow, SurfaceKind::Default,
             true, activeRepair ? 1.5f : 0.7f);
    }
}

void RepairBaySystem::drawOverheadScannerArm(const Bay& bay, const LightingSystem& lighting,
                                             int side, float railZ, float timeSec,
                                             bool activeRepair, float phaseOff) const {
    const float fSide = static_cast<float>(side);
    auto emit = [&](Vector3 localCenter, Vector3 size, Color color,
                    SurfaceKind surface = SurfaceKind::Metal,
                    bool emissive = false, float emissiveIntensity = 1.0f) {
        lighting.drawCube(bayLocalToWorld(bay, localCenter), size, color,
                          bay.yaw, emissive, emissiveIntensity, 0.0f, 0.0f,
                          surface, 1.0f);
    };
    auto emitSegment = [&](Vector3 localA, Vector3 localB, float width, float height,
                           Color color, SurfaceKind surface = SurfaceKind::Metal) {
        const Vector3 wA = bayLocalToWorld(bay, localA);
        const Vector3 wB = bayLocalToWorld(bay, localB);
        const Vector3 d = Vector3Subtract(wB, wA);
        const float len = Vector3Length(d);
        if (len < 1e-4f) return;
        const Vector3 mid = Vector3Scale(Vector3Add(wA, wB), 0.5f);
        const float segYaw = std::atan2(d.x, d.z);
        const float horiz = std::hypot(d.x, d.z);
        const float segPitch = std::atan2(-d.y, horiz);
        lighting.drawCube(mid, Vector3{width, height, len}, color,
                          segYaw, false, 1.0f, segPitch, 0.0f, surface, 1.0f);
    };

    const float sweepZ = activeRepair
                             ? std::sin(timeSec * 2.8f + phaseOff) * 2.15f
                             : std::sin(timeSec * 0.55f + phaseOff) * 0.45f;
    const float curZ = railZ + sweepZ;
    const float trackX = fSide * 1.45f;
    const float railY = kPortalClearH - 0.20f;

    // Overhead crane trolley rolling on the longitudinal ceiling girder.
    emit(Vector3{trackX, railY, curZ}, Vector3{0.58f, 0.34f, 1.10f},
         kPanelDark, SurfaceKind::Metal);
    emit(Vector3{trackX, railY - 0.24f, curZ}, Vector3{0.44f, 0.24f, 0.54f},
         kWeldArmYellow, SurfaceKind::Metal);

    const Vector3 pTop{trackX, railY - 0.34f, curZ};
    const Vector3 pMid{
        trackX - fSide * (activeRepair ? 0.32f : 0.12f),
        railY - (activeRepair ? 1.38f : 1.05f),
        curZ + (activeRepair ? std::cos(timeSec * 3.1f + phaseOff) * 0.28f : 0.0f),
    };
    const Vector3 pHead{
        trackX - fSide * (activeRepair ? 0.65f : 0.24f),
        railY - (activeRepair ? 2.25f : 1.55f),
        curZ,
    };

    emitSegment(pTop, pMid, 0.22f, 0.22f, kWeldArmYellow, SurfaceKind::Metal);
    emit(pMid, Vector3{0.34f, 0.34f, 0.34f}, kFrameSteel, SurfaceKind::Metal);
    emitSegment(pMid, pHead, 0.18f, 0.18f, kArmorSteel, SurfaceKind::Metal);

    // Wide dual-optic laser diagnostic & calibration scanner head.
    emit(pHead, Vector3{0.58f, 0.26f, 0.72f}, kPanelDark, SurfaceKind::Metal);
    emit(Vector3{pHead.x, pHead.y - 0.15f, pHead.z},
         Vector3{0.42f, 0.08f, 0.54f}, activeRepair ? kCyanGlow : kEmeraldGlow,
         SurfaceKind::Default, true, activeRepair ? 1.75f : 0.85f);
}

void RepairBaySystem::drawOperationalBay3D(const Bay& bay, const LightingSystem& lighting,
                                           float timeSec, bool activeRepair,
                                           BakedSurfaceBuffers* bakeOut) const {
    auto emit = [&](Vector3 localCenter, Vector3 size, Color color,
                    SurfaceKind surface = SurfaceKind::Metal,
                    bool emissive = false, float emissiveIntensity = 1.0f,
                    float pitch = 0.0f, float roll = 0.0f, float taper = 1.0f) {
        if (bakeOut != nullptr) {
            if (emissive || surface == SurfaceKind::Default) return;
            bakeOut->appendBox(surface, bayLocalToWorld(bay, localCenter), size,
                               bay.yaw, pitch, roll, color,
                               LightingSystem::kFaceAll, taper);
            return;
        }
        // Static architectural geometry already rendered via bay.staticCache!
        if (!emissive && surface != SurfaceKind::Default) return;
        lighting.drawCube(bayLocalToWorld(bay, localCenter), size, color,
                          bay.yaw, emissive, emissiveIntensity, pitch, roll,
                          surface, taper);
    };

    // 1. Heavy concrete & industrial steel floor platform with beveled drive-through aprons.
    emit(Vector3{0.0f, 0.09f, 0.0f},
         Vector3{kOuterHalfW * 2.0f + 1.2f, 0.18f, kHalfLength * 2.0f + 1.6f},
         kDeckConcrete, SurfaceKind::Concrete, false, 1.0f, 0.0f, 0.0f, 0.96f);
    emit(Vector3{0.0f, 0.20f, 0.0f},
         Vector3{kInteriorHalfW * 1.88f, 0.05f, kHalfLength * 1.94f},
         kDeckTrim, SurfaceKind::IndustrialFloor);

    // Beveled concrete entrance threshold slabs + portal safety bollards at +/-Z.
    for (int end = -1; end <= 1; end += 2) {
        const float fEnd = static_cast<float>(end);
        emit(Vector3{0.0f, 0.08f, fEnd * (kHalfLength + 0.95f)},
             Vector3{kInteriorHalfW * 1.92f, 0.14f, 1.35f},
             kDeckConcrete, SurfaceKind::Concrete, false, 1.0f,
             fEnd * 0.09f, 0.0f, 0.94f);
        emit(Vector3{0.0f, 0.22f, fEnd * (kHalfLength - 0.22f)},
             Vector3{kInteriorHalfW * 1.72f, 0.04f, 0.48f},
             kHazardYellow, SurfaceKind::Metal);
        for (int side = -1; side <= 1; side += 2) {
            const float bx = static_cast<float>(side) * (kInteriorHalfW + 0.55f);
            const float bz = fEnd * (kHalfLength + 0.85f);
            emit(Vector3{bx, 0.65f, bz}, Vector3{0.58f, 1.30f, 0.58f},
                 kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.86f);
            emit(Vector3{bx, 1.05f, bz}, Vector3{0.62f, 0.22f, 0.62f},
                 kHazardYellow, SurfaceKind::Metal);
            emit(Vector3{bx, 1.34f, bz}, Vector3{0.34f, 0.14f, 0.34f},
                 activeRepair ? kEmeraldGlow : kCyanGlow, SurfaceKind::Default, true, 1.15f);
        }
    }

    // Illuminated emerald-cyan floor guide rails running through both open portals.
    for (int side = -1; side <= 1; side += 2) {
        emit(Vector3{static_cast<float>(side) * (kInteriorHalfW - 0.28f), 0.24f, 0.0f},
             Vector3{0.18f, 0.06f, kHalfLength * 1.88f},
             activeRepair ? kEmeraldGlow : kCyanGlow, SurfaceKind::Default, true,
             activeRepair ? 1.65f : 0.95f);
    }

    // Heavy central mech service turntable pad with 4 hydraulic foot-lock clamps.
    emit(Vector3{0.0f, 0.23f, 0.0f}, Vector3{3.6f, 0.06f, 3.6f},
         kHazardYellow, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.94f);
    emit(Vector3{0.0f, 0.26f, 0.0f}, Vector3{3.0f, 0.05f, 3.0f},
         kPanelDark, SurfaceKind::IndustrialFloor);
    // Diagnostic glow ring framing the turntable.
    for (int side = -1; side <= 1; side += 2) {
        emit(Vector3{static_cast<float>(side) * 1.42f, 0.29f, 0.0f},
             Vector3{0.10f, 0.04f, 2.75f}, activeRepair ? kEmeraldGlow : kCyanGlow,
             SurfaceKind::Default, true, activeRepair ? 1.6f : 0.85f);
        emit(Vector3{0.0f, 0.29f, static_cast<float>(side) * 1.42f},
             Vector3{2.75f, 0.04f, 0.10f}, activeRepair ? kEmeraldGlow : kCyanGlow,
             SurfaceKind::Default, true, activeRepair ? 1.6f : 0.85f);
        for (int end = -1; end <= 1; end += 2) {
            emit(Vector3{static_cast<float>(side) * 1.68f, 0.34f, static_cast<float>(end) * 1.68f},
                 Vector3{0.52f, 0.26f, 0.52f}, kFrameSteel, SurfaceKind::Metal);
        }
    }

    // 2. Heavy armored side service walls (left & right), interior machinery & exterior tanks.
    for (int side = -1; side <= 1; side += 2) {
        const float fSide = static_cast<float>(side);
        const float sx = fSide * (kInteriorHalfW + kWallThickness * 0.5f);
        // Thick armored lower skirt + industrial recessed upper wall panels.
        emit(Vector3{sx, 1.55f, 0.0f},
             Vector3{kWallThickness, 2.95f, kHalfLength * 1.94f},
             kFrameSteel, SurfaceKind::IndustrialWall);
        emit(Vector3{sx, 5.05f, 0.0f},
             Vector3{kWallThickness * 0.86f, 4.15f, kHalfLength * 1.82f},
             kArmorSteel, SurfaceKind::IndustrialWall);
        // Hazard bumper rail & inner armored curb along floor edge.
        emit(Vector3{fSide * (kInteriorHalfW + 0.04f), 0.56f, 0.0f},
             Vector3{0.14f, 0.36f, kHalfLength * 1.88f}, kHazardYellow, SurfaceKind::Metal);
        // Longitudinal steel slide track for the wall-mounted robotic repair arms!
        emit(Vector3{fSide * (kInteriorHalfW - 0.04f), 3.60f, 0.0f},
             Vector3{0.20f, 0.38f, kHalfLength * 1.62f}, kPanelDark, SurfaceKind::Metal);
        emit(Vector3{fSide * (kInteriorHalfW - 0.08f), 3.60f, 0.0f},
             Vector3{0.10f, 0.14f, kHalfLength * 1.58f}, kArmorSteel, SurfaceKind::Metal);
        // Upper cable conduit & hydraulic supply bus line.
        emit(Vector3{fSide * (kInteriorHalfW - 0.04f), 5.65f, 0.0f},
             Vector3{0.22f, 0.28f, kHalfLength * 1.68f}, kWeldArmYellow, SurfaceKind::Metal);

        // Dual interior glowing diagnostic telemetry consoles per wall (front & rear alcoves).
        for (const float cz : {-3.6f, 3.6f}) {
            emit(Vector3{fSide * (kInteriorHalfW + 0.02f), 2.15f, cz},
                 Vector3{0.18f, 1.35f, 2.25f}, kPanelDark, SurfaceKind::Metal);
            emit(Vector3{fSide * (kInteriorHalfW - 0.06f), 2.20f, cz},
                 Vector3{0.06f, 0.92f, 1.85f}, kCyanGlow, SurfaceKind::Default, true, 0.95f);
        }
        // Central wall vertical power core conduit bay.
        emit(Vector3{fSide * (kInteriorHalfW + 0.02f), 2.05f, 0.0f},
             Vector3{0.24f, 2.60f, 1.65f}, kPanelDark, SurfaceKind::Metal);
        for (const float pz : {-0.48f, 0.0f, 0.48f}) {
            emit(Vector3{fSide * (kInteriorHalfW - 0.09f), 2.05f, pz},
                 Vector3{0.12f, 2.10f, 0.22f},
                 activeRepair ? kEmeraldGlow : kCyanGlow, SurfaceKind::Default, true,
                 activeRepair ? 1.45f : 0.85f);
        }

        // Exterior mechanical detail: twin pressurized coolant tanks + armored power cabinet.
        const float extX = fSide * (kOuterHalfW + 0.48f);
        for (const float tz : {-3.55f, 3.55f}) {
            emit(Vector3{extX, 2.65f, tz}, Vector3{0.92f, 4.45f, 0.92f},
                 kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.92f);
            emit(Vector3{extX, 1.55f, tz}, Vector3{0.98f, 0.24f, 0.98f},
                 kHazardYellow, SurfaceKind::Metal);
            emit(Vector3{extX, 3.75f, tz}, Vector3{0.98f, 0.24f, 0.98f},
                 kHazardYellow, SurfaceKind::Metal);
            emit(Vector3{extX, 5.05f, tz}, Vector3{0.68f, 0.42f, 0.68f},
                 kPanelDark, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.72f);
        }
        emit(Vector3{extX, 2.15f, 0.0f}, Vector3{0.82f, 3.65f, 2.55f},
             kFrameSteel, SurfaceKind::IndustrialWall);
        emit(Vector3{extX + fSide * 0.42f, 2.65f, 0.0f}, Vector3{0.08f, 1.85f, 1.95f},
             kPanelDark, SurfaceKind::Metal);
    }

    // 3. Four heavy vaulted gantry arches framing the 12.8u walk-through bay.
    const float archZs[4] = {-kHalfLength + 0.85f, -2.05f, 2.05f, kHalfLength - 0.85f};
    for (float az : archZs) {
        for (int side = -1; side <= 1; side += 2) {
            const float fSide = static_cast<float>(side);
            const float px = fSide * (kInteriorHalfW + kWallThickness * 0.5f);
            // Main ribbed gantry column + flared base plinth.
            emit(Vector3{px, kOuterHeight * 0.5f, az},
                 Vector3{kWallThickness + 0.28f, kOuterHeight, 0.98f},
                 kFrameSteel, SurfaceKind::Metal);
            emit(Vector3{px, 0.55f, az},
                 Vector3{kWallThickness + 0.62f, 1.10f, 1.28f},
                 kPanelDark, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.85f);
            // Heavy diagonal inner upper knee brace with hazard yellow stripe.
            emit(Vector3{fSide * (kInteriorHalfW - 0.28f), kPortalClearH - 0.35f, az},
                 Vector3{1.05f, 0.62f, 0.72f}, kHazardYellow, SurfaceKind::Metal,
                 false, 1.0f, 0.0f, fSide * 0.68f);
            // Exterior structural buttress fin.
            emit(Vector3{fSide * (kOuterHalfW + 0.52f), 2.45f, az},
                 Vector3{1.10f, 4.70f, 0.56f}, kFrameSteel, SurfaceKind::Metal,
                 false, 1.0f, 0.0f, fSide * -0.18f, 0.65f);
        }
        // Massive tapered overhead box-girder crossbeam.
        emit(Vector3{0.0f, kPortalClearH + 0.90f, az},
             Vector3{kOuterHalfW * 2.0f + 0.75f, 1.35f, 1.05f},
             kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.90f);
        emit(Vector3{0.0f, kPortalClearH + 0.22f, az},
             Vector3{kInteriorHalfW * 1.85f, 0.22f, 0.88f},
             kHazardYellow, SurfaceKind::Metal);
    }

    // 4. Longitudinal roof spine, twin overhead crane rails, HVAC rooftop units & portal signboards.
    emit(Vector3{0.0f, kPortalClearH + 1.52f, 0.0f},
         Vector3{3.8f, 0.62f, kHalfLength * 1.94f}, kFrameSteel, SurfaceKind::Metal);
    for (int side = -1; side <= 1; side += 2) {
        const float fSide = static_cast<float>(side);
        // Twin longitudinal ceiling crane rails for the overhead scanner arms.
        emit(Vector3{fSide * 1.45f, kPortalClearH - 0.05f, 0.0f},
             Vector3{0.34f, 0.36f, kHalfLength * 1.78f}, kPanelDark, SurfaceKind::Metal);
        // Side roof cowling plates.
        emit(Vector3{fSide * 2.75f, kPortalClearH + 1.28f, 0.0f},
             Vector3{1.85f, 0.36f, kHalfLength * 1.72f}, kArmorSteel, SurfaceKind::Metal,
             false, 1.0f, 0.0f, fSide * -0.14f);
    }
    // Full-length recessed overhead diagnostic bay floodlight strip.
    emit(Vector3{0.0f, kPortalClearH + 0.16f, 0.0f},
         Vector3{0.82f, 0.14f, kHalfLength * 1.66f},
         activeRepair ? kEmeraldGlow : kCyanGlow, SurfaceKind::Default, true, 1.35f);

    // Rooftop heavy HVAC / coolant condenser housings & central comms beacon mast.
    for (const float uz : {-3.4f, 3.4f}) {
        emit(Vector3{0.0f, kOuterHeight + 0.42f, uz},
             Vector3{2.45f, 0.92f, 2.25f}, kPanelDark, SurfaceKind::Metal,
             false, 1.0f, 0.0f, 0.0f, 0.92f);
        emit(Vector3{0.0f, kOuterHeight + 0.92f, uz},
             Vector3{1.85f, 0.16f, 1.65f}, kArmorSteel, SurfaceKind::Metal);
    }
    emit(Vector3{0.0f, kOuterHeight + 1.35f, 0.0f},
         Vector3{0.34f, 2.45f, 0.34f}, kFrameSteel, SurfaceKind::Metal,
         false, 1.0f, 0.0f, 0.0f, 0.65f);
    emit(Vector3{0.0f, kOuterHeight + 2.68f, 0.0f},
         Vector3{0.48f, 0.36f, 0.48f}, activeRepair ? kCyanGlow : kEmeraldGlow,
         SurfaceKind::Default, true, 1.55f);

    // Glowing overhead portal header signboards above both +/-Z entrances.
    for (int end = -1; end <= 1; end += 2) {
        const float fEnd = static_cast<float>(end);
        const float ez = fEnd * (kHalfLength - 0.12f);
        emit(Vector3{0.0f, kPortalClearH + 0.95f, ez + fEnd * 0.45f},
             Vector3{4.4f, 0.72f, 0.24f}, kPanelDark, SurfaceKind::Metal);
        emit(Vector3{0.0f, kPortalClearH + 0.95f, ez + fEnd * 0.58f},
             Vector3{3.85f, 0.38f, 0.10f}, activeRepair ? kCyanGlow : kEmeraldGlow,
             SurfaceKind::Default, true, 1.25f);
    }

    if (bakeOut != nullptr) return;

    // 5. Six articulated multi-jointed robotic repair arms:
    //    - 4 side wall rail arms (2 plasma welders + 2 hydraulic limb manipulator claws)
    //    - 2 overhead gantry crane laser diagnostic scanner arms
    drawSideRepairArm(bay, lighting, -1,  2.15f, 3.60f, timeSec, activeRepair, true,  0.0f);
    drawSideRepairArm(bay, lighting,  1,  2.15f, 3.60f, timeSec, activeRepair, true,  1.8f);
    drawSideRepairArm(bay, lighting, -1, -2.15f, 4.15f, timeSec, activeRepair, false, 3.1f);
    drawSideRepairArm(bay, lighting,  1, -2.15f, 4.15f, timeSec, activeRepair, false, 4.7f);
    drawOverheadScannerArm(bay, lighting, -1,  0.85f, timeSec, activeRepair, 0.4f);
    drawOverheadScannerArm(bay, lighting,  1, -0.85f, timeSec, activeRepair, 2.9f);
}

void RepairBaySystem::drawDamagedBay3D(const Bay& bay, const LightingSystem& lighting,
                                       float timeSec,
                                       BakedSurfaceBuffers* bakeOut) const {
    auto emit = [&](Vector3 localCenter, Vector3 size, Color color,
                    SurfaceKind surface = SurfaceKind::Metal,
                    bool emissive = false, float emissiveIntensity = 1.0f,
                    float pitch = 0.0f, float roll = 0.0f, float taper = 1.0f) {
        if (bakeOut != nullptr) {
            if (emissive || surface == SurfaceKind::Default) return;
            bakeOut->appendBox(surface, bayLocalToWorld(bay, localCenter), size,
                               bay.yaw, pitch, roll, color,
                               LightingSystem::kFaceAll, taper);
            return;
        }
        // Static damaged bay structure & slumped arms rendered via bay.staticCache!
        if (!emissive && surface != SurfaceKind::Default) return;
        lighting.drawCube(bayLocalToWorld(bay, localCenter), size, color,
                          bay.yaw, emissive, emissiveIntensity, pitch, roll,
                          surface, taper);
    };
    auto emitSegment = [&](Vector3 localA, Vector3 localB, float width, float height,
                           Color color, SurfaceKind surface = SurfaceKind::Metal,
                           float taper = 1.0f) {
        if (bakeOut == nullptr) return;  // baked into bay.staticCache
        const Vector3 wA = bayLocalToWorld(bay, localA);
        const Vector3 wB = bayLocalToWorld(bay, localB);
        const Vector3 d = Vector3Subtract(wB, wA);
        const float len = Vector3Length(d);
        if (len < 1e-4f) return;
        const Vector3 mid = Vector3Scale(Vector3Add(wA, wB), 0.5f);
        const float segYaw = std::atan2(d.x, d.z);
        const float horiz = std::hypot(d.x, d.z);
        const float segPitch = std::atan2(-d.y, horiz);
        bakeOut->appendBox(surface, mid, Vector3{width, height, len},
                           segYaw, segPitch, 0.0f, color,
                           LightingSystem::kFaceAll, taper);
    };

    const float blink = std::sin(timeSec * 4.5f + bay.position.x * 0.1f);
    const bool pulseOn = blink > -0.15f;
    const bool flickerOn = std::sin(timeSec * 13.7f + bay.position.z * 0.3f) > -0.2f;

    // Helper: draw a detailed articulated industrial repair arm (same multi-jointed
    // carriage, shoulder drum, hydraulic pistons, elbow servo, forearm & welder/claw
    // head as the operational bay, posed slumped, crooked, or collapsed!).
    auto emitDamagedSideArm = [&](int side, Vector3 pMount, Vector3 pShoulder,
                                  Vector3 pElbow, Vector3 pWrist, Vector3 pTip,
                                  bool welderTool, bool tornOff, bool dimAmberLight) {
        const float fSide = static_cast<float>(side);
        if (!tornOff) {
            emit(pMount, Vector3{0.34f, 0.92f, 1.05f}, kPanelDark, SurfaceKind::Metal,
                 false, 1.0f, 0.06f, fSide * 0.08f);
            emit(Vector3{pMount.x - fSide * 0.16f, pMount.y, pMount.z},
                 Vector3{0.26f, 0.62f, 0.72f}, kFrameSteel, SurfaceKind::Metal);
            emit(Vector3{pMount.x - fSide * 0.02f, pMount.y + 0.50f, pMount.z},
                 Vector3{0.20f, 0.10f, 0.65f},
                 dimAmberLight ? kDamageAmberGlow : kRustMetal,
                 SurfaceKind::Default, dimAmberLight, dimAmberLight ? 1.15f : 1.0f);
        }
        // Shoulder actuator drum + axle collar.
        emit(pShoulder, Vector3{0.44f, 0.48f, 0.48f}, kWeldArmYellow, SurfaceKind::Metal);
        emit(pShoulder, Vector3{0.52f, 0.26f, 0.26f}, kPanelDark, SurfaceKind::Metal);
        // Heavy upper boom + parallel hydraulic piston cylinder.
        emitSegment(pShoulder, pElbow, 0.28f, 0.32f,
                    tornOff ? kRustMetal : kWeldArmYellow, SurfaceKind::Metal);
        const Vector3 pPistA{pShoulder.x + fSide * 0.12f, pShoulder.y + 0.32f, pShoulder.z};
        const Vector3 pPistB{
            pShoulder.x + (pElbow.x - pShoulder.x) * 0.62f,
            pShoulder.y + (pElbow.y - pShoulder.y) * 0.62f + 0.20f,
            pShoulder.z + (pElbow.z - pShoulder.z) * 0.62f,
        };
        emitSegment(pPistA, pPistB, 0.12f, 0.12f, kArmorSteel, SurfaceKind::Metal);
        // Armored elbow servo housing.
        emit(pElbow, Vector3{0.46f, 0.46f, 0.46f}, kFrameSteel, SurfaceKind::Metal);
        emit(Vector3{pElbow.x, pElbow.y + 0.24f, pElbow.z},
             Vector3{0.22f, 0.08f, 0.22f},
             dimAmberLight ? kDamageRedGlow : kScorchChar,
             SurfaceKind::Default, dimAmberLight, dimAmberLight ? 1.1f : 1.0f);
        // Tapered forearm + hydraulic rod + wrist gimbal collar.
        emitSegment(pElbow, pWrist, 0.22f, 0.24f,
                    tornOff ? kScorchChar : kArmorSteel, SurfaceKind::Metal, 0.86f);
        const Vector3 pRodA{pElbow.x, pElbow.y + 0.20f, pElbow.z};
        const Vector3 pRodB{
            pElbow.x + (pWrist.x - pElbow.x) * 0.70f,
            pElbow.y + (pWrist.y - pElbow.y) * 0.70f + 0.14f,
            pElbow.z + (pWrist.z - pElbow.z) * 0.70f,
        };
        emitSegment(pRodA, pRodB, 0.09f, 0.09f, kWeldArmYellow, SurfaceKind::Metal);
        emit(pWrist, Vector3{0.30f, 0.30f, 0.30f}, kPanelDark, SurfaceKind::Metal);
        if (welderTool) {
            emitSegment(pWrist, pTip, 0.20f, 0.20f, kFrameSteel, SurfaceKind::Metal, 0.72f);
            for (const float oy : {-0.11f, 0.11f}) {
                emitSegment(Vector3{pWrist.x, pWrist.y + oy, pWrist.z},
                            Vector3{pTip.x - fSide * 0.10f, pTip.y + oy * 0.6f, pTip.z},
                            0.06f, 0.06f, kHazardYellow, SurfaceKind::Metal);
            }
        } else {
            const Vector3 pPalm = Vector3Scale(Vector3Add(pWrist, pTip), 0.5f);
            emitSegment(pWrist, pPalm, 0.24f, 0.26f, kWeldArmYellow, SurfaceKind::Metal);
            for (const float jSign : {-1.0f, 1.0f}) {
                const Vector3 jawMid{pPalm.x - fSide * 0.16f, pPalm.y + jSign * 0.22f, pPalm.z};
                const Vector3 jawEnd{pTip.x - fSide * 0.12f, pTip.y + jSign * 0.12f, pTip.z};
                emitSegment(pPalm, jawMid, 0.09f, 0.11f, kArmorSteel, SurfaceKind::Metal);
                emitSegment(jawMid, jawEnd, 0.08f, 0.09f, kPanelDark, SurfaceKind::Metal);
            }
        }
    };

    // 1. Full-size concrete & industrial steel floor platform (matching operational bay
    //    footprint 12.8u x 8.9u), beveled entrance ramps, portal bollards & turntable pad.
    emit(Vector3{0.0f, 0.09f, 0.0f},
         Vector3{kOuterHalfW * 2.0f + 1.2f, 0.18f, kHalfLength * 2.0f + 1.6f},
         kDeckConcrete, SurfaceKind::Concrete, false, 1.0f, 0.0f, 0.0f, 0.96f);
    emit(Vector3{0.0f, 0.20f, 0.0f},
         Vector3{kInteriorHalfW * 1.88f, 0.05f, kHalfLength * 1.94f},
         kDeckTrim, SurfaceKind::IndustrialFloor);
    // Blast scorch patches across the right-center walkway.
    emit(Vector3{0.85f, 0.23f, 0.95f}, Vector3{3.6f, 0.04f, 4.4f},
         kScorchChar, SurfaceKind::Concrete);
    emit(Vector3{-0.75f, 0.23f, -2.65f}, Vector3{2.4f, 0.03f, 2.2f},
         kScorchChar, SurfaceKind::Concrete);

    // Beveled entrance threshold ramps + hazard strips + 4 portal bollards (3 standing, 1 knocked down).
    for (int end = -1; end <= 1; end += 2) {
        const float fEnd = static_cast<float>(end);
        emit(Vector3{0.0f, 0.08f, fEnd * (kHalfLength + 0.95f)},
             Vector3{kInteriorHalfW * 1.92f, 0.14f, 1.35f},
             kDeckConcrete, SurfaceKind::Concrete, false, 1.0f,
             fEnd * 0.09f, 0.0f, 0.94f);
        emit(Vector3{end > 0 ? -0.45f : 0.0f, 0.22f, fEnd * (kHalfLength - 0.22f)},
             Vector3{end > 0 ? kInteriorHalfW * 1.25f : kInteriorHalfW * 1.72f, 0.04f, 0.48f},
             kHazardYellow, SurfaceKind::Metal);
        for (int side = -1; side <= 1; side += 2) {
            const float bx = static_cast<float>(side) * (kInteriorHalfW + 0.55f);
            const float bz = fEnd * (kHalfLength + 0.85f);
            if (end > 0 && side > 0) {
                // Front-right bollard sheared off and toppled sideways!
                emit(Vector3{bx + 0.35f, 0.30f, bz + 0.25f}, Vector3{0.56f, 1.15f, 0.56f},
                     kRustMetal, SurfaceKind::Metal, false, 1.0f, 0.42f, 1.18f, 0.86f);
            } else {
                const bool litBollard = (side < 0) && pulseOn;
                const float tilt = (end > 0) ? -0.10f : 0.04f;
                emit(Vector3{bx, 0.65f, bz}, Vector3{0.58f, 1.30f, 0.58f},
                     kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, tilt, 0.86f);
                emit(Vector3{bx, 1.05f, bz}, Vector3{0.62f, 0.22f, 0.62f},
                     kHazardYellow, SurfaceKind::Metal, false, 1.0f, 0.0f, tilt);
                emit(Vector3{bx, 1.34f, bz}, Vector3{0.34f, 0.14f, 0.34f},
                     litBollard ? kDamageAmberGlow : kScorchChar, SurfaceKind::Default,
                     litBollard, litBollard ? 1.15f : 0.2f);
            }
        }
    }

    // Damaged floor guide rails (left flickering dim amber segments, right broken).
    emit(Vector3{-(kInteriorHalfW - 0.28f), 0.24f, -1.35f},
         Vector3{0.18f, 0.06f, kHalfLength * 1.25f},
         flickerOn ? kDamageAmberGlow : kScorchChar, SurfaceKind::Default,
         flickerOn, flickerOn ? 0.85f : 0.2f);
    emit(Vector3{kInteriorHalfW - 0.28f, 0.24f, -3.1f},
         Vector3{0.18f, 0.06f, 4.4f}, kRustMetal, SurfaceKind::Metal);

    // Same central mech service turntable pad + 4 hydraulic foot-lock clamps (cracked & tilted).
    emit(Vector3{0.08f, 0.23f, 0.05f}, Vector3{3.6f, 0.06f, 3.6f},
         kHazardYellow, SurfaceKind::Metal, false, 1.0f, 0.02f, -0.03f, 0.94f);
    emit(Vector3{0.08f, 0.26f, 0.05f}, Vector3{3.0f, 0.05f, 3.0f},
         kPanelDark, SurfaceKind::IndustrialFloor, false, 1.0f, 0.02f, -0.03f);
    // Half-dead diagnostic turntable ring (left + rear bars flickering red/amber).
    emit(Vector3{-1.34f, 0.29f, 0.05f}, Vector3{0.10f, 0.04f, 2.75f},
         pulseOn ? kDamageRedGlow : kScorchChar, SurfaceKind::Default,
         pulseOn, pulseOn ? 0.95f : 0.2f);
    emit(Vector3{0.08f, 0.29f, -1.37f}, Vector3{2.40f, 0.04f, 0.10f},
         kRustMetal, SurfaceKind::Metal);
    for (int side = -1; side <= 1; side += 2) {
        for (int end = -1; end <= 1; end += 2) {
            const bool blasted = (side > 0 && end > 0);
            emit(Vector3{static_cast<float>(side) * 1.68f + (blasted ? 0.25f : 0.0f),
                         0.34f, static_cast<float>(end) * 1.68f},
                 Vector3{0.52f, 0.26f, 0.52f},
                 blasted ? kRustMetal : kFrameSteel, SurfaceKind::Metal,
                 false, 1.0f, blasted ? 0.22f : 0.0f, blasted ? -0.35f : 0.0f);
        }
    }

    // 2. Heavy armored side service walls (same full footprint & industrial detailing:
    //    left wall mostly intact with upper front blast breach; right wall standing on
    //    rear half and blown jagged on front half), plus exterior tanks & power cabinets!
    const float lx = -(kInteriorHalfW + kWallThickness * 0.5f);
    const float rx =  (kInteriorHalfW + kWallThickness * 0.5f);

    // --- LEFT SIDE (-X): mostly intact armored wall, tracks, consoles & exterior tanks ---
    emit(Vector3{lx, 1.55f, 0.0f},
         Vector3{kWallThickness, 2.95f, kHalfLength * 1.94f},
         kFrameSteel, SurfaceKind::IndustrialWall);
    // Upper left wall intact across rear & mid sections, jaggedly blown out at front-top.
    emit(Vector3{lx, 5.05f, -1.45f},
         Vector3{kWallThickness * 0.86f, 4.15f, kHalfLength * 1.38f},
         kArmorSteel, SurfaceKind::IndustrialWall);
    emit(Vector3{lx, 4.15f, 4.15f},
         Vector3{kWallThickness * 0.86f, 2.25f, 3.2f},
         kRustMetal, SurfaceKind::IndustrialWall, false, 1.0f, 0.04f, -0.05f);
    // Hazard floor bumper rail, longitudinal arm slide track & upper yellow bus conduit.
    emit(Vector3{-(kInteriorHalfW + 0.04f), 0.56f, 0.0f},
         Vector3{0.14f, 0.36f, kHalfLength * 1.88f}, kHazardYellow, SurfaceKind::Metal);
    emit(Vector3{-(kInteriorHalfW - 0.04f), 3.60f, -0.45f},
         Vector3{0.20f, 0.38f, kHalfLength * 1.48f}, kPanelDark, SurfaceKind::Metal);
    emit(Vector3{-(kInteriorHalfW - 0.08f), 3.60f, -0.45f},
         Vector3{0.10f, 0.14f, kHalfLength * 1.44f}, kArmorSteel, SurfaceKind::Metal);
    emit(Vector3{-(kInteriorHalfW - 0.04f), 5.65f, -1.55f},
         Vector3{0.22f, 0.28f, kHalfLength * 1.22f}, kWeldArmYellow, SurfaceKind::Metal);
    // Dual left diagnostic consoles (rear flickering dim amber, front shattered dark).
    emit(Vector3{-(kInteriorHalfW + 0.02f), 2.15f, -3.6f},
         Vector3{0.18f, 1.35f, 2.25f}, kPanelDark, SurfaceKind::Metal);
    emit(Vector3{-(kInteriorHalfW - 0.06f), 2.20f, -3.6f},
         Vector3{0.06f, 0.92f, 1.85f},
         flickerOn ? kDamageAmberGlow : kScorchChar, SurfaceKind::Default,
         flickerOn, flickerOn ? 0.85f : 0.2f);
    emit(Vector3{-(kInteriorHalfW + 0.02f), 2.15f, 3.6f},
         Vector3{0.18f, 1.35f, 2.25f}, kScorchChar, SurfaceKind::Metal,
         false, 1.0f, 0.05f, 0.08f);
    // Left central vertical power core conduit bay (1 pulsing red cell, 2 dead).
    emit(Vector3{-(kInteriorHalfW + 0.02f), 2.05f, 0.0f},
         Vector3{0.24f, 2.60f, 1.65f}, kPanelDark, SurfaceKind::Metal);
    for (int p = -1; p <= 1; ++p) {
        const bool cellLit = (p == 0) && pulseOn;
        emit(Vector3{-(kInteriorHalfW - 0.09f), 2.05f, static_cast<float>(p) * 0.48f},
             Vector3{0.12f, 2.10f, 0.22f},
             cellLit ? kDamageRedGlow : kScorchChar, SurfaceKind::Default,
             cellLit, cellLit ? 1.15f : 0.2f);
    }
    // Left exterior coolant tanks (rear intact, front leaning/scorched) + power cabinet.
    const float extL = -(kOuterHalfW + 0.48f);
    emit(Vector3{extL, 2.65f, -3.55f}, Vector3{0.92f, 4.45f, 0.92f},
         kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.92f);
    emit(Vector3{extL, 1.55f, -3.55f}, Vector3{0.98f, 0.24f, 0.98f},
         kHazardYellow, SurfaceKind::Metal);
    emit(Vector3{extL, 3.75f, -3.55f}, Vector3{0.98f, 0.24f, 0.98f},
         kHazardYellow, SurfaceKind::Metal);
    emit(Vector3{extL, 5.05f, -3.55f}, Vector3{0.68f, 0.42f, 0.68f},
         kPanelDark, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.72f);
    // Front-left tank tilted & charred.
    emit(Vector3{extL - 0.18f, 2.35f, 3.55f}, Vector3{0.92f, 4.25f, 0.92f},
         kRustMetal, SurfaceKind::Metal, false, 1.0f, 0.14f, 0.22f, 0.92f);
    emit(Vector3{extL, 2.15f, 0.0f}, Vector3{0.82f, 3.65f, 2.55f},
         kFrameSteel, SurfaceKind::IndustrialWall);
    emit(Vector3{extL - 0.42f, 2.65f, 0.0f}, Vector3{0.08f, 1.85f, 1.95f},
         kPanelDark, SurfaceKind::Metal);

    // --- RIGHT SIDE (+X): rear half standing, front-mid blasted open ---
    emit(Vector3{rx, 1.55f, -2.55f},
         Vector3{kWallThickness, 2.95f, 7.2f},
         kFrameSteel, SurfaceKind::IndustrialWall);
    emit(Vector3{rx, 4.75f, -3.65f},
         Vector3{kWallThickness * 0.86f, 3.55f, 4.8f},
         kArmorSteel, SurfaceKind::IndustrialWall, false, 1.0f, -0.02f, 0.03f);
    // Front-right lower jagged wall stub (blast gap in middle).
    emit(Vector3{rx, 1.15f, 4.15f},
         Vector3{kWallThickness, 2.15f, 3.9f},
         kRustMetal, SurfaceKind::IndustrialWall, false, 1.0f, -0.04f, -0.06f);
    emit(Vector3{kInteriorHalfW + 0.04f, 0.56f, -2.55f},
         Vector3{0.14f, 0.36f, 7.0f}, kHazardYellow, SurfaceKind::Metal);
    // Broken right slide rail + bent hydraulic bus pipe.
    emit(Vector3{kInteriorHalfW - 0.04f, 3.60f, -3.15f},
         Vector3{0.20f, 0.38f, 5.4f}, kPanelDark, SurfaceKind::Metal,
         false, 1.0f, 0.06f, 0.04f);
    emit(Vector3{kInteriorHalfW - 0.04f, 5.45f, -3.65f},
         Vector3{0.22f, 0.28f, 4.6f}, kWeldArmYellow, SurfaceKind::Metal,
         false, 1.0f, 0.14f, 0.0f);
    // Right rear dead console + scorched central power core shell.
    emit(Vector3{kInteriorHalfW + 0.02f, 2.15f, -3.6f},
         Vector3{0.18f, 1.35f, 2.25f}, kPanelDark, SurfaceKind::Metal);
    emit(Vector3{kInteriorHalfW - 0.06f, 2.20f, -3.6f},
         Vector3{0.06f, 0.92f, 1.85f}, kScorchChar, SurfaceKind::Metal);
    emit(Vector3{kInteriorHalfW + 0.02f, 1.65f, 0.0f},
         Vector3{0.24f, 1.80f, 1.65f}, kScorchChar, SurfaceKind::Metal);
    // Right exterior machinery: intact rear coolant tank + toppled front coolant tank + cabinet.
    const float extR = kOuterHalfW + 0.48f;
    emit(Vector3{extR, 2.65f, -3.55f}, Vector3{0.92f, 4.45f, 0.92f},
         kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.92f);
    emit(Vector3{extR, 1.55f, -3.55f}, Vector3{0.98f, 0.24f, 0.98f},
         kHazardYellow, SurfaceKind::Metal);
    emit(Vector3{extR, 3.75f, -3.55f}, Vector3{0.98f, 0.24f, 0.98f},
         kHazardYellow, SurfaceKind::Metal);
    emit(Vector3{extR, 5.05f, -3.55f}, Vector3{0.68f, 0.42f, 0.68f},
         kPanelDark, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.72f);
    // Toppled ruptured front-right coolant tank lying on the ground beside the bay.
    emit(Vector3{extR + 0.45f, 0.56f, 3.35f}, Vector3{0.92f, 0.92f, 4.1f},
         kRustMetal, SurfaceKind::Metal, false, 1.0f, 0.04f, 0.16f);
    emit(Vector3{extR, 1.75f, 0.0f}, Vector3{0.82f, 2.85f, 2.55f},
         kRustMetal, SurfaceKind::IndustrialWall, false, 1.0f, 0.03f, -0.08f);

    // 3. Four full-size vaulted gantry arches (same 9.2u silhouette, flared plinths,
    //    buttress fins, knee braces & tapered overhead box-girders — half destroyed!).
    const float archZs[4] = {-kHalfLength + 0.85f, -2.05f, 2.05f, kHalfLength - 0.85f};
    const float colHLeft[4]  = {kOuterHeight, kOuterHeight, 6.2f, kOuterHeight};
    const float colHRight[4] = {kOuterHeight * 0.94f, 6.6f, 3.2f, 5.6f};
    for (int a = 0; a < 4; ++a) {
        const float az = archZs[a];
        const float heights[2] = {colHLeft[a], colHRight[a]};
        for (int sIdx = 0; sIdx < 2; ++sIdx) {
            const int side = (sIdx == 0) ? -1 : 1;
            const float fSide = static_cast<float>(side);
            const float px = fSide * (kInteriorHalfW + kWallThickness * 0.5f);
            const float h = heights[sIdx];
            const bool broken = (h < kOuterHeight - 0.8f);
            const float tilt = broken ? (fSide * 0.06f) : 0.0f;
            // Ribbed gantry column + flared base plinth + exterior buttress fin.
            emit(Vector3{px, h * 0.5f, az},
                 Vector3{kWallThickness + 0.28f, h, 0.98f},
                 broken ? kRustMetal : kFrameSteel, SurfaceKind::Metal,
                 false, 1.0f, 0.0f, tilt);
            emit(Vector3{px, 0.55f, az},
                 Vector3{kWallThickness + 0.62f, 1.10f, 1.28f},
                 kPanelDark, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.85f);
            emit(Vector3{fSide * (kOuterHalfW + 0.52f), std::min(2.45f, h * 0.55f), az},
                 Vector3{1.10f, std::min(4.70f, h * 0.92f), 0.56f},
                 broken ? kRustMetal : kFrameSteel, SurfaceKind::Metal,
                 false, 1.0f, 0.0f, fSide * -0.18f, 0.65f);
            // Diagonal inner upper knee brace with hazard yellow stripe where column reaches top.
            if (h >= kPortalClearH + 0.4f) {
                emit(Vector3{fSide * (kInteriorHalfW - 0.28f), kPortalClearH - 0.35f, az},
                     Vector3{1.05f, 0.62f, 0.72f}, kHazardYellow, SurfaceKind::Metal,
                     false, 1.0f, 0.0f, fSide * 0.68f);
            }
        }
    }

    // Overhead tapered box-girder crossbeams across the 4 arches:
    // Arch 0 (rear portal): intact full-span tapered crossbeam, cracked/tilted slightly on right!
    emit(Vector3{0.0f, kPortalClearH + 0.82f, archZs[0]},
         Vector3{kOuterHalfW * 2.0f + 0.75f, 1.35f, 1.05f},
         kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.05f, 0.90f);
    emit(Vector3{0.0f, kPortalClearH + 0.14f, archZs[0]},
         Vector3{kInteriorHalfW * 1.85f, 0.22f, 0.88f},
         kHazardYellow, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.05f);
    // Arch 1 (mid-rear): sagging fractured crossbeam sloping from intact left to broken right!
    emit(Vector3{-0.15f, kPortalClearH - 0.15f, archZs[1]},
         Vector3{kOuterHalfW * 1.92f, 1.28f, 1.02f},
         kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.02f, 0.24f, 0.90f);
    emit(Vector3{-0.20f, kPortalClearH - 0.80f, archZs[1]},
         Vector3{kInteriorHalfW * 1.65f, 0.20f, 0.86f},
         kHazardYellow, SurfaceKind::Metal, false, 1.0f, 0.02f, 0.24f);
    // Arch 2 (mid-front): blown completely apart — snapped left stub jutting inward!
    emit(Vector3{-2.45f, 5.95f, archZs[2]},
         Vector3{3.6f, 1.12f, 0.98f},
         kRustMetal, SurfaceKind::Metal, false, 1.0f, 0.04f, 0.34f, 0.88f);
    // Arch 3 (front portal): massive front portal header sagging diagonally onto broken right column!
    emit(Vector3{-0.10f, kPortalClearH - 0.35f, archZs[3]},
         Vector3{kOuterHalfW * 2.0f + 0.45f, 1.32f, 1.05f},
         kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.02f, 0.30f, 0.90f);
    emit(Vector3{-0.15f, kPortalClearH - 1.02f, archZs[3]},
         Vector3{kInteriorHalfW * 1.75f, 0.22f, 0.88f},
         kHazardYellow, SurfaceKind::Metal, false, 1.0f, 0.02f, 0.30f);

    // 4. Half-intact roof spine, twin crane rails, side roof cowlings, rooftop HVAC & beacon mast.
    // Rear half of the roof spine & angled cowling plates intact over Arches 0..1!
    emit(Vector3{-0.15f, kPortalClearH + 1.45f, -3.15f},
         Vector3{3.8f, 0.62f, 6.4f}, kFrameSteel, SurfaceKind::Metal,
         false, 1.0f, 0.04f, 0.06f);
    emit(Vector3{-2.75f, kPortalClearH + 1.24f, -2.55f},
         Vector3{1.85f, 0.36f, 7.6f}, kArmorSteel, SurfaceKind::Metal,
         false, 1.0f, 0.02f, 0.14f);
    emit(Vector3{2.75f, kPortalClearH + 0.92f, -3.85f},
         Vector3{1.85f, 0.36f, 4.8f}, kRustMetal, SurfaceKind::Metal,
         false, 1.0f, 0.06f, -0.22f);
    // Twin ceiling crane rails (left extends 70% of bay, right sheared off at mid-bay).
    emit(Vector3{-1.45f, kPortalClearH - 0.12f, -1.65f},
         Vector3{0.34f, 0.36f, 8.2f}, kPanelDark, SurfaceKind::Metal,
         false, 1.0f, 0.04f, 0.0f);
    emit(Vector3{1.45f, kPortalClearH - 0.35f, -3.45f},
         Vector3{0.34f, 0.36f, 4.8f}, kRustMetal, SurfaceKind::Metal,
         false, 1.0f, 0.12f, 0.0f);
    // Recessed overhead bay floodlight strip (rear section flickering dim amber-red).
    emit(Vector3{-0.15f, kPortalClearH + 0.08f, -3.45f},
         Vector3{0.82f, 0.14f, 4.8f},
         flickerOn ? kDamageAmberGlow : kScorchChar, SurfaceKind::Default,
         flickerOn, flickerOn ? 0.85f : 0.2f, 0.04f, 0.06f);

    // Rooftop HVAC / coolant condenser housing (rear intact!) + bent central comms beacon mast.
    emit(Vector3{0.0f, kOuterHeight + 0.36f, -3.4f},
         Vector3{2.45f, 0.92f, 2.25f}, kPanelDark, SurfaceKind::Metal,
         false, 1.0f, 0.03f, 0.06f, 0.92f);
    emit(Vector3{0.0f, kOuterHeight + 0.86f, -3.4f},
         Vector3{1.85f, 0.16f, 1.65f}, kArmorSteel, SurfaceKind::Metal,
         false, 1.0f, 0.03f, 0.06f);
    // Bent rooftop comms beacon mast + blinking red/amber hazard beacon!
    emit(Vector3{-0.45f, kOuterHeight + 1.15f, -0.55f},
         Vector3{0.34f, 2.35f, 0.34f}, kFrameSteel, SurfaceKind::Metal,
         false, 1.0f, 0.18f, 0.26f, 0.65f);
    emit(Vector3{-0.95f, kOuterHeight + 2.25f, -0.25f},
         Vector3{0.48f, 0.36f, 0.48f},
         pulseOn ? kDamageRedGlow : kDamageAmberGlow, SurfaceKind::Default,
         true, pulseOn ? 1.65f : 0.85f);

    // Portal header signboards above both +/-Z entrances (matching operational bay,
    // cracked/tilted with flickering red-amber warning bars!).
    for (int end = -1; end <= 1; end += 2) {
        const float fEnd = static_cast<float>(end);
        const float ez = fEnd * (kHalfLength - 0.12f);
        const float hdrY = (end > 0) ? (kPortalClearH - 0.30f) : (kPortalClearH + 0.88f);
        const float hdrRoll = (end > 0) ? 0.30f : 0.05f;
        const bool signLit = (end > 0) ? pulseOn : !pulseOn;
        emit(Vector3{-0.10f, hdrY, ez + fEnd * 0.45f},
             Vector3{4.4f, 0.72f, 0.24f}, kPanelDark, SurfaceKind::Metal,
             false, 1.0f, 0.0f, hdrRoll);
        emit(Vector3{-0.55f, hdrY + (end > 0 ? 0.12f : 0.0f), ez + fEnd * 0.58f},
             Vector3{2.45f, 0.36f, 0.10f},
             signLit ? kDamageRedGlow : kDamageAmberGlow, SurfaceKind::Default,
             signLit || flickerOn, signLit ? 1.35f : 0.55f, 0.0f, hdrRoll);
    }

    // 5. Six detailed multi-jointed robotic repair arms matching the operational bay's
    //    exact silhouettes (4 side wall rail arms + 2 overhead gantry scanner arms) in
    //    drooping, slumped, sparking, and collapsed states!
    // (a) Front-left welder arm: slumped down & sparking intermittently!
    emitDamagedSideArm(
        -1,
        Vector3{-(kInteriorHalfW - 0.14f), 3.55f, 2.15f},
        Vector3{-(kInteriorHalfW - 0.44f), 3.48f, 2.15f},
        Vector3{-2.05f, 2.65f, 1.85f},
        Vector3{-1.65f, 1.85f, 1.95f},
        Vector3{-1.45f, 1.45f, 2.05f},
        /*welderTool=*/true, /*tornOff=*/false, /*dimAmberLight=*/pulseOn);
    // (b) Rear-left hydraulic manipulator claw arm: powered down, folded crookedly on rail.
    emitDamagedSideArm(
        -1,
        Vector3{-(kInteriorHalfW - 0.14f), 4.10f, -2.15f},
        Vector3{-(kInteriorHalfW - 0.44f), 4.10f, -2.15f},
        Vector3{-2.15f, 4.75f, -2.05f},
        Vector3{-1.85f, 3.65f, -1.85f},
        Vector3{-1.55f, 3.35f, -1.75f},
        /*welderTool=*/false, /*tornOff=*/false, /*dimAmberLight=*/flickerOn);
    // (c) Rear-right hydraulic manipulator claw arm: sagging limp toward center walkway.
    emitDamagedSideArm(
        1,
        Vector3{kInteriorHalfW - 0.14f, 3.60f, -2.35f},
        Vector3{kInteriorHalfW - 0.44f, 3.52f, -2.35f},
        Vector3{2.10f, 3.05f, -2.10f},
        Vector3{1.75f, 2.15f, -1.95f},
        Vector3{1.45f, 1.85f, -1.85f},
        /*welderTool=*/false, /*tornOff=*/false, /*dimAmberLight=*/false);
    // (d) Front-right welder arm: sheared off blasted wall & collapsed onto floor rubble!
    emitDamagedSideArm(
        1,
        Vector3{kInteriorHalfW - 0.20f, 1.40f, 2.45f},
        Vector3{2.65f, 1.15f, 2.45f},
        Vector3{1.95f, 0.72f, 1.95f},
        Vector3{1.35f, 0.44f, 1.55f},
        Vector3{1.05f, 0.34f, 1.35f},
        /*welderTool=*/true, /*tornOff=*/true, /*dimAmberLight=*/false);

    // (e) Two overhead gantry crane diagnostic scanner arms (rear-left hanging intact-crooked,
    //     rear-right snapped & dangling off broken ceiling crane track).
    const float railY = kPortalClearH - 0.25f;
    // Left overhead scanner trolley + arm hanging crookedly.
    emit(Vector3{-1.45f, railY, -1.25f}, Vector3{0.58f, 0.34f, 1.10f},
         kPanelDark, SurfaceKind::Metal);
    emit(Vector3{-1.45f, railY - 0.24f, -1.25f}, Vector3{0.44f, 0.24f, 0.54f},
         kWeldArmYellow, SurfaceKind::Metal);
    const Vector3 oLTop{-1.45f, railY - 0.34f, -1.25f};
    const Vector3 oLMid{-1.15f, railY - 1.55f, -1.05f};
    const Vector3 oLHead{-0.85f, railY - 2.45f, -0.95f};
    emitSegment(oLTop, oLMid, 0.22f, 0.22f, kWeldArmYellow, SurfaceKind::Metal);
    emit(oLMid, Vector3{0.34f, 0.34f, 0.34f}, kFrameSteel, SurfaceKind::Metal);
    emitSegment(oLMid, oLHead, 0.18f, 0.18f, kArmorSteel, SurfaceKind::Metal);
    emit(oLHead, Vector3{0.58f, 0.26f, 0.72f}, kPanelDark, SurfaceKind::Metal,
         false, 1.0f, 0.28f, -0.32f);
    emit(Vector3{oLHead.x, oLHead.y - 0.15f, oLHead.z}, Vector3{0.42f, 0.08f, 0.54f},
         flickerOn ? kDamageAmberGlow : kScorchChar, SurfaceKind::Default,
         flickerOn, flickerOn ? 0.95f : 0.2f, 0.28f, -0.32f);

    // Right overhead scanner arm dangling sharply from the sheared rear-right rail.
    emit(Vector3{1.45f, railY - 0.30f, -3.55f}, Vector3{0.58f, 0.34f, 1.10f},
         kRustMetal, SurfaceKind::Metal, false, 1.0f, 0.18f, 0.12f);
    const Vector3 oRTop{1.45f, railY - 0.58f, -3.55f};
    const Vector3 oRMid{1.22f, railY - 1.95f, -3.15f};
    const Vector3 oRHead{0.95f, railY - 2.95f, -2.85f};
    emitSegment(oRTop, oRMid, 0.22f, 0.22f, kRustMetal, SurfaceKind::Metal);
    emit(oRMid, Vector3{0.34f, 0.34f, 0.34f}, kScorchChar, SurfaceKind::Metal);
    emitSegment(oRMid, oRHead, 0.18f, 0.18f, kWeldArmYellow, SurfaceKind::Metal);
    emit(oRHead, Vector3{0.56f, 0.24f, 0.68f}, kScorchChar, SurfaceKind::Metal,
         false, 1.0f, 0.45f, 0.38f);

    // 6. Scattered scorched armor plating & concrete rubble tucked around the blown-out
    //    front-right wall breach and bay perimeter (keeping the bay interior recognizable).
    const Vector3 rubblePos[6] = {
        { 2.85f, 0.42f,  1.25f},
        { 3.45f, 0.36f, -0.55f},
        { 2.45f, 0.34f,  4.45f},
        {-2.65f, 0.34f,  4.75f},
        { 2.75f, 0.36f, -4.65f},
        {-2.55f, 0.38f, -4.85f},
    };
    const Vector3 rubbleSize[6] = {
        {1.35f, 0.64f, 1.25f},
        {1.15f, 0.56f, 1.45f},
        {1.05f, 0.48f, 0.98f},
        {1.15f, 0.48f, 1.05f},
        {1.20f, 0.52f, 1.00f},
        {1.25f, 0.58f, 1.12f},
    };
    for (int i = 0; i < 6; ++i) {
        emit(rubblePos[i], rubbleSize[i], (i % 2 == 0) ? kRubbleGrey : kScorchChar,
             (i % 2 == 0) ? SurfaceKind::Concrete : SurfaceKind::Metal,
             false, 1.0f, 0.14f * static_cast<float>(i - 2),
             0.18f * static_cast<float>((i % 3) - 1));
    }
}

void RepairBaySystem::prewarmDrawCaches(const LightingSystem& lighting) const {
    for (const Bay& bay : bays_) {
        if (!bay.cacheBuilt || bay.cacheDamaged != bay.damaged) {
            BakedSurfaceBuffers buf;
            if (bay.damaged) {
                drawDamagedBay3D(bay, lighting, 0.0f, &buf);
            } else {
                drawOperationalBay3D(bay, lighting, 0.0f, false, &buf);
            }
            // Replace with a fresh StaticCubeMeshCache so old VAOs route through
            // deferUnloadMesh (fixes VRAM leak & stale surface geometry on repair).
            auto nextCache = std::make_unique<StaticCubeMeshCache>();
            uploadBakedSurfaceBuffers(buf, *nextCache);
            bay.staticCache = std::move(nextCache);
            bay.cacheBuilt = true;
            bay.cacheDamaged = bay.damaged;
        }
    }
}

void RepairBaySystem::draw(const LightingSystem& lighting, const geom::Frustum* frustum,
                           float timeSec, const Vector3* cameraPos) const {
    const bool shadowPass = lighting.isShadowPass();
    const float cullMax = lighting.activeCullRange(24.0f);
    const float fogMaxSq = cullMax * cullMax;
    for (size_t i = 0; i < bays_.size(); ++i) {
        const Bay& bay = bays_[i];
        const Vector3 center{bay.position.x, bay.position.y + kOuterHeight * 0.5f,
                             bay.position.z};
        if (cameraPos != nullptr) {
            // Skip underground bay when outdoors and surface bays when deep underground.
            if (bay.position.y < -1.0f && cameraPos->y >= 1.5f) continue;
            if (bay.position.y >= -1.0f && cameraPos->y < -3.0f) continue;
            if (Vector3DistanceSqr(*cameraPos, center) > fogMaxSq) continue;
        }
        if (frustum) {
            if (!frustum->intersectsSphere(center, kHalfLength + 6.5f)) continue;
        }
        const bool activeRepair =
            (cycleState_ == CycleState::Repairing && activeBayIndex_ == static_cast<int>(i));

        // Lazily bake all static bay structure into a GPU StaticCubeMeshCache
        // (skipped during shadow passes so shadow slots never steal bake work).
        if (!shadowPass && (!bay.cacheBuilt || bay.cacheDamaged != bay.damaged)) {
            BakedSurfaceBuffers buf;
            if (bay.damaged) {
                drawDamagedBay3D(bay, lighting, 0.0f, &buf);
            } else {
                drawOperationalBay3D(bay, lighting, 0.0f, false, &buf);
            }
            auto nextCache = std::make_unique<StaticCubeMeshCache>();
            uploadBakedSurfaceBuffers(buf, *nextCache);
            bay.staticCache = std::move(nextCache);
            bay.cacheBuilt = true;
            bay.cacheDamaged = bay.damaged;
        }
        if (bay.staticCache) {
            const bool farBand =
                (!shadowPass && cameraPos != nullptr &&
                 Vector3DistanceSqr(*cameraPos, center) > 125.0f * 125.0f);
            for (int s = 0; s < kSurfaceKindCount; ++s) {
                if (bay.staticCache->meshes[s].vertexCount > 0) {
                    lighting.queueStaticCubeMesh(bay.staticCache->meshes[s],
                                                 static_cast<SurfaceKind>(s), farBand);
                }
            }
        }

        // Dynamic overlay: pulsing/flickering warning strips (+ 6 animated arms if operational).
        // Skip during shadow passes — static bay shell already casts the full architectural shadow.
        if (!shadowPass) {
            if (bay.damaged) {
                drawDamagedBay3D(bay, lighting, timeSec, nullptr);
            } else {
                drawOperationalBay3D(bay, lighting, timeSec, activeRepair, nullptr);
            }
        }
    }
}

void RepairBaySystem::drawEffects(float timeSec, const Vector3* cameraPos) const {
    // 1. Wide holographic scanning beam + plasma welding arcs from all 4 side repair arms!
    if (cycleState_ == CycleState::Repairing && activeBayIndex_ >= 0 &&
        activeBayIndex_ < static_cast<int>(bays_.size())) {
        const Bay& bay = bays_[static_cast<size_t>(activeBayIndex_)];
        const float sweep = std::sin(timeSec * 3.4f) * 2.1f;
        const float scanY = 0.7f + (std::sin(timeSec * 2.9f) * 0.5f + 0.5f) * 4.4f;

        // Wide holographic diagnostic scan ring sweeping up & down the mech.
        const Vector3 p0 = bayLocalToWorld(bay, Vector3{-2.15f, scanY, sweep - 0.85f});
        const Vector3 p1 = bayLocalToWorld(bay, Vector3{ 2.15f, scanY, sweep - 0.85f});
        const Vector3 p2 = bayLocalToWorld(bay, Vector3{ 2.15f, scanY, sweep + 0.85f});
        const Vector3 p3 = bayLocalToWorld(bay, Vector3{-2.15f, scanY, sweep + 0.85f});
        DrawLine3D(p0, p1, kCyanGlow);
        DrawLine3D(p1, p2, kCyanGlow);
        DrawLine3D(p2, p3, kCyanGlow);
        DrawLine3D(p3, p0, kCyanGlow);

        // Plasma welding beams & spark bursts from the exact articulated side repair arm tips.
        struct ArmSpec { int side; float railZ; float mountY; float phaseOff; bool welder; };
        const ArmSpec arms[4] = {
            {-1,  2.15f, 3.60f, 0.0f, true},
            { 1,  2.15f, 3.60f, 1.8f, true},
            {-1, -2.15f, 4.15f, 3.1f, false},
            { 1, -2.15f, 4.15f, 4.7f, false},
        };
        for (const ArmSpec& a : arms) {
            const float fSide = static_cast<float>(a.side);
            const Vector3 tipLocal =
                sideArmTipLocal(a.side, a.railZ, a.mountY, timeSec, true, a.phaseOff);
            const Vector3 tip = bayLocalToWorld(bay, tipLocal);
            const Vector3 target = bayLocalToWorld(
                bay, Vector3{fSide * 0.42f,
                             1.65f + std::sin(timeSec * 7.4f + a.phaseOff) * 1.15f,
                             std::cos(timeSec * 5.8f + a.phaseOff) * 0.55f});
            DrawLine3D(tip, target,
                       a.welder ? Color{135, 255, 238, 240} : Color{255, 206, 118, 220});
            DrawSphere(target, 0.16f + 0.06f * std::sin(timeSec * 28.0f + a.phaseOff),
                       Color{255, 244, 185, 230});
        }
    }

    // 2. Intermittent electrical sparks from the slumped front-left welder arm on damaged bays.
    const float sparkRangeSq = 180.0f * 180.0f;
    for (const Bay& bay : bays_) {
        if (!bay.damaged) continue;
        if (cameraPos != nullptr) {
            if (bay.position.y < -1.0f && cameraPos->y >= 1.5f) continue;
            if (bay.position.y >= -1.0f && cameraPos->y < -3.0f) continue;
            if (Vector3DistanceSqr(*cameraPos, bay.position) > sparkRangeSq) continue;
        }
        const float phase = std::fmod(timeSec * 2.3f + bay.position.x * 0.07f, 1.0f);
        if (phase > 0.24f) continue;
        const Vector3 origin = bayLocalToWorld(bay, Vector3{-1.45f, 1.45f, 2.05f});
        for (int s = 0; s < 5; ++s) {
            const float a = static_cast<float>(s) * 1.26f + timeSec * 12.0f;
            const Vector3 end{
                origin.x + std::cos(a) * (0.55f + phase * 2.0f),
                origin.y - 0.35f - phase * 2.2f,
                origin.z + std::sin(a) * (0.55f + phase * 2.0f),
            };
            DrawLine3D(origin, end, Color{255, 210, 110, 225});
        }
    }
}

std::vector<bool> RepairBaySystem::captureDamagedStates() const {
    std::vector<bool> states;
    states.reserve(bays_.size());
    for (const Bay& bay : bays_) {
        states.push_back(bay.damaged);
    }
    return states;
}

void RepairBaySystem::applyDamagedStates(const std::vector<bool>& damagedStates,
                                         LightingSystem* lighting) {
    const size_t n = std::min(bays_.size(), damagedStates.size());
    for (size_t i = 0; i < n; ++i) {
        if (bays_[i].damaged != damagedStates[i]) {
            bays_[i].damaged = damagedStates[i];
            syncBayLights(bays_[i], lighting);
        }
    }
}

bool RepairBaySystem::consumeToast(std::string& outMessage) {
    if (pendingToast_.empty()) return false;
    outMessage = std::move(pendingToast_);
    pendingToast_.clear();
    return true;
}
