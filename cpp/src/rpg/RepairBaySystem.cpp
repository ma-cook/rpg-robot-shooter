#include "rpg/RepairBaySystem.hpp"

#include "core/Input.hpp"

#include <algorithm>
#include <cmath>

#include "math/Geom.hpp"
#include "player/CameraController.hpp"
#include "player/PlayerRobot.hpp"
#include "ui/ScrapIcon.hpp"
#include "world/Arena.hpp"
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

    const Vector3 overheadPos{bay.position.x, bay.position.y + kPortalClearH - 0.35f,
                              bay.position.z};
    const Vector3 beaconPos{bay.position.x, bay.position.y + kOuterHeight + 0.55f,
                            bay.position.z};
    const uint32_t seed = static_cast<uint32_t>(
        std::fabs(bay.position.x * 31.0f + bay.position.z * 17.0f));

    if (bay.damaged) {
        // Damaged bay: dim sputtering amber-red hazard illumination.
        bay.lightIds[0] = lighting->registerPointLight(
            overheadPos, Vector3{1.0f, 0.34f, 0.16f}, 1.35f, 16.0f,
            true, seed + 7u, true);
        bay.lightIds[1] = lighting->registerPointLight(
            beaconPos, Vector3{1.0f, 0.52f, 0.14f}, 1.05f, 18.0f,
            true, seed + 29u, true);
    } else {
        // Operational bay: crisp steady emerald-cyan diagnostic glow.
        bay.lightIds[0] = lighting->registerPointLight(
            overheadPos, Vector3{0.34f, 0.96f, 0.86f}, 2.4f, 22.0f,
            false, 0u, true);
        bay.lightIds[1] = lighting->registerPointLight(
            beaconPos, Vector3{0.28f, 0.92f, 0.62f}, 1.35f, 24.0f,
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
    const float carried = inventory.totalWeightOf(ItemId::ScrapMetal);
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

    const float carried = inventory.totalWeightOf(ItemId::ScrapMetal);
    if (carried + 1e-3f < kFacilityRepairCostTons) {
        pendingToast_ = TextFormat("INSUFFICIENT SCRAP METAL (NEED %.1ft)",
                                   kFacilityRepairCostTons);
        return false;
    }

    const float spent = inventory.removeItem(ItemId::ScrapMetal, kFacilityRepairCostTons);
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
    if (!br.needsRepair) {
        pendingToast_ = "ROBOT ALREADY AT FULL INTEGRITY";
        return false;
    }

    const float cost = br.fullCostTons * frac;
    const float carried = inventory.totalWeightOf(ItemId::ScrapMetal);
    if (carried + 1e-3f < cost) {
        pendingToast_ = "INSUFFICIENT SCRAP METAL";
        return false;
    }

    if (cost > 1e-4f) {
        inventory.removeItem(ItemId::ScrapMetal, cost);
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

    const float carried = inventory.totalWeightOf(ItemId::ScrapMetal);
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
    const float carried = inventory.totalWeightOf(ItemId::ScrapMetal);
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

    const bool accHov = isHovered(acceptBtn);
    DrawRectangleRec(acceptBtn, canAfford ? (accHov ? kBtnRepairHover : kBtnRepairBg)
                                          : kBtnDisabledBg);
    DrawRectangleLinesEx(acceptBtn, 1.5f,
                         canAfford ? kBtnRepairBorder : kBtnDisabledBorder);
    drawCenteredText(br.needsRepair ? "ACCEPT REPAIR" : "NO DAMAGE",
                     acceptBtn, 16, canAfford ? kBodyText : kMutedText);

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

void RepairBaySystem::drawOperationalBay3D(const Bay& bay, const LightingSystem& lighting,
                                           float timeSec, bool activeRepair) const {
    auto emit = [&](Vector3 localCenter, Vector3 size, Color color,
                    SurfaceKind surface = SurfaceKind::Metal,
                    bool emissive = false, float emissiveIntensity = 1.0f,
                    float pitch = 0.0f, float roll = 0.0f, float taper = 1.0f) {
        lighting.drawCube(bayLocalToWorld(bay, localCenter), size, color,
                          bay.yaw, emissive, emissiveIntensity, pitch, roll,
                          surface, taper);
    };

    // 1. Heavy concrete & steel floor platform with low drive-through aprons at +/-Z.
    emit(Vector3{0.0f, 0.06f, 0.0f}, Vector3{kOuterHalfW * 2.0f + 0.4f, 0.12f, kHalfLength * 2.0f + 0.6f},
         kDeckConcrete, SurfaceKind::Concrete);
    emit(Vector3{0.0f, 0.13f, 0.0f}, Vector3{kInteriorHalfW * 1.72f, 0.03f, kHalfLength * 1.88f},
         kDeckTrim, SurfaceKind::Metal);

    // Illuminated emerald-cyan floor guide rails running through both open portals.
    for (int side = -1; side <= 1; side += 2) {
        emit(Vector3{static_cast<float>(side) * (kInteriorHalfW - 0.18f), 0.16f, 0.0f},
             Vector3{0.12f, 0.05f, kHalfLength * 1.82f},
             activeRepair ? kEmeraldGlow : kCyanGlow, SurfaceKind::Default, true,
             activeRepair ? 1.5f : 0.9f);
    }

    // Center alignment pad.
    emit(Vector3{0.0f, 0.15f, 0.0f}, Vector3{1.6f, 0.03f, 1.6f}, kHazardYellow, SurfaceKind::Metal);
    emit(Vector3{0.0f, 0.16f, 0.0f}, Vector3{1.25f, 0.03f, 1.25f}, kPanelDark, SurfaceKind::Metal);

    // 2. Solid industrial side walls (left & right), leaving front & back portals open.
    for (int side = -1; side <= 1; side += 2) {
        const float sx = static_cast<float>(side) * (kInteriorHalfW + kWallThickness * 0.5f);
        // Lower armored skirt.
        emit(Vector3{sx, 1.05f, 0.0f}, Vector3{kWallThickness, 2.0f, kHalfLength * 1.92f},
             kFrameSteel, SurfaceKind::Metal);
        // Upper recessed instrumentation wall.
        emit(Vector3{sx, 3.05f, 0.0f}, Vector3{kWallThickness * 0.84f, 2.1f, kHalfLength * 1.74f},
             kArmorSteel, SurfaceKind::Metal);
        // Hazard yellow bumper stripe along inner base.
        emit(Vector3{static_cast<float>(side) * (kInteriorHalfW + 0.03f), 0.42f, 0.0f},
             Vector3{0.08f, 0.24f, kHalfLength * 1.84f}, kHazardYellow, SurfaceKind::Metal);
        // Glowing diagnostic console screen inside each wall.
        emit(Vector3{static_cast<float>(side) * (kInteriorHalfW + 0.02f), 2.35f, 0.0f},
             Vector3{0.08f, 0.85f, 1.65f}, kPanelDark, SurfaceKind::Metal);
        emit(Vector3{static_cast<float>(side) * (kInteriorHalfW - 0.01f), 2.38f, 0.0f},
             Vector3{0.04f, 0.58f, 1.38f}, kCyanGlow, SurfaceKind::Default, true, 0.85f);
    }

    // 3. Three vaulted gantry arches framing the walk-through bay (front, mid, rear).
    const float archZs[3] = {-kHalfLength + 0.55f, 0.0f, kHalfLength - 0.55f};
    for (float az : archZs) {
        for (int side = -1; side <= 1; side += 2) {
            const float px = static_cast<float>(side) * (kInteriorHalfW + kWallThickness * 0.5f);
            emit(Vector3{px, kOuterHeight * 0.5f, az},
                 Vector3{kWallThickness + 0.14f, kOuterHeight, 0.68f},
                 kFrameSteel, SurfaceKind::Metal);
            // Diagonal upper knee brace.
            emit(Vector3{static_cast<float>(side) * (kInteriorHalfW - 0.15f), kPortalClearH - 0.2f, az},
                 Vector3{0.58f, 0.42f, 0.52f}, kHazardYellow, SurfaceKind::Metal,
                 false, 1.0f, 0.0f, static_cast<float>(side) * 0.65f);
        }
        // Overhead crossbeam.
        emit(Vector3{0.0f, kPortalClearH + 0.52f, az},
             Vector3{kOuterHalfW * 2.0f + 0.25f, 0.78f, 0.74f},
             kArmorSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.92f);
    }

    // 4. Longitudinal roof spine, overhead light strip, and status beacon.
    emit(Vector3{0.0f, kPortalClearH + 0.88f, 0.0f},
         Vector3{2.1f, 0.36f, kHalfLength * 1.92f}, kFrameSteel, SurfaceKind::Metal);
    emit(Vector3{0.0f, kPortalClearH + 0.16f, 0.0f},
         Vector3{0.46f, 0.10f, kHalfLength * 1.55f},
         activeRepair ? kEmeraldGlow : kCyanGlow, SurfaceKind::Default, true, 1.25f);

    // Overhead status beacons above both entry portals.
    for (int end = -1; end <= 1; end += 2) {
        const float ez = static_cast<float>(end) * (kHalfLength - 0.2f);
        emit(Vector3{0.0f, kOuterHeight + 0.16f, ez}, Vector3{1.15f, 0.26f, 0.22f},
             kEmeraldGlow, SurfaceKind::Default, true, 1.15f);
    }

    // 5. Twin articulated overhead robotic welder arms (animate during active repair!).
    const float weldSweep = activeRepair ? std::sin(timeSec * 5.2f) * 0.45f : 0.0f;
    const float weldPitch = activeRepair ? 0.35f + std::sin(timeSec * 7.8f) * 0.18f : 0.12f;
    for (int side = -1; side <= 1; side += 2) {
        const float ax = static_cast<float>(side) * 1.15f;
        const float az = static_cast<float>(side) * 0.65f + weldSweep * static_cast<float>(side);
        emit(Vector3{ax, kPortalClearH - 0.35f, az}, Vector3{0.24f, 0.90f, 0.24f},
             kWeldArmYellow, SurfaceKind::Metal, false, 1.0f, weldPitch,
             static_cast<float>(side) * 0.22f);
        emit(Vector3{ax - static_cast<float>(side) * 0.18f, kPortalClearH - 0.92f, az},
             Vector3{0.16f, 0.56f, 0.16f}, kFrameSteel, SurfaceKind::Metal, false, 1.0f,
             -weldPitch * 0.8f, static_cast<float>(side) * -0.35f);
    }
}

void RepairBaySystem::drawDamagedBay3D(const Bay& bay, const LightingSystem& lighting,
                                       float timeSec) const {
    auto emit = [&](Vector3 localCenter, Vector3 size, Color color,
                    SurfaceKind surface = SurfaceKind::Metal,
                    bool emissive = false, float emissiveIntensity = 1.0f,
                    float pitch = 0.0f, float roll = 0.0f, float taper = 1.0f) {
        lighting.drawCube(bayLocalToWorld(bay, localCenter), size, color,
                          bay.yaw, emissive, emissiveIntensity, pitch, roll,
                          surface, taper);
    };

    // 1. Cracked scorched concrete pad with blackened blast mark in the center.
    emit(Vector3{0.0f, 0.06f, 0.0f},
         Vector3{kOuterHalfW * 2.0f + 0.4f, 0.12f, kHalfLength * 2.0f + 0.6f},
         kRubbleGrey, SurfaceKind::Concrete);
    emit(Vector3{0.25f, 0.13f, -0.3f}, Vector3{2.4f, 0.04f, 3.1f},
         kScorchChar, SurfaceKind::Concrete);

    // 2. Half-destroyed side walls: left wall partially intact & scorched,
    //    right wall blown down to jagged waist-high stubs!
    const float lx = -(kInteriorHalfW + kWallThickness * 0.5f);
    emit(Vector3{lx, 0.95f, -0.55f}, Vector3{kWallThickness, 1.85f, kHalfLength * 1.45f},
         kFrameSteel, SurfaceKind::Metal);
    emit(Vector3{lx, 2.35f, -1.65f}, Vector3{kWallThickness * 0.86f, 1.35f, 2.4f},
         kRustMetal, SurfaceKind::Metal, false, 1.0f, 0.04f, -0.06f);
    // Scorched dead console on left wall.
    emit(Vector3{-(kInteriorHalfW + 0.02f), 1.9f, -1.55f},
         Vector3{0.10f, 0.72f, 1.25f}, kScorchChar, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.08f);

    const float rx = (kInteriorHalfW + kWallThickness * 0.5f);
    // Right wall shattered into two low broken concrete/steel segments.
    emit(Vector3{rx, 0.62f, -2.1f}, Vector3{kWallThickness, 1.22f, 2.6f},
         kRustMetal, SurfaceKind::Metal, false, 1.0f, 0.05f, 0.09f);
    emit(Vector3{rx, 0.88f, 2.15f}, Vector3{kWallThickness, 1.72f, 2.2f},
         kFrameSteel, SurfaceKind::Metal, false, 1.0f, -0.06f, -0.05f);

    // 3. Broken arches: rear arch standing tilted, middle arch missing roof,
    //    front arch half-collapsed diagonally across the upper bay!
    // Rear arch (tilted, cracked).
    emit(Vector3{lx, 2.45f, -kHalfLength + 0.55f}, Vector3{0.96f, 4.9f, 0.68f},
         kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0.03f, -0.04f);
    emit(Vector3{rx, 2.10f, -kHalfLength + 0.55f}, Vector3{0.96f, 4.1f, 0.68f},
         kRustMetal, SurfaceKind::Metal, false, 1.0f, -0.04f, 0.06f);
    emit(Vector3{-0.35f, kPortalClearH + 0.15f, -kHalfLength + 0.55f},
         Vector3{4.4f, 0.72f, 0.72f}, kRustMetal, SurfaceKind::Metal,
         false, 1.0f, 0.0f, 0.14f);

    // Front arch: left pillar standing, right pillar snapped off, roof girder collapsed at angle!
    emit(Vector3{lx, 2.35f, kHalfLength - 0.55f}, Vector3{0.96f, 4.7f, 0.68f},
         kFrameSteel, SurfaceKind::Metal);
    emit(Vector3{rx, 1.05f, kHalfLength - 0.55f}, Vector3{0.96f, 2.1f, 0.68f},
         kScorchChar, SurfaceKind::Metal, false, 1.0f, 0.08f, 0.12f);
    // Collapsed tilted roof girder hanging down from left pillar toward right side.
    emit(Vector3{-0.15f, 3.25f, kHalfLength - 0.55f}, Vector3{4.6f, 0.62f, 0.66f},
         kHazardYellow, SurfaceKind::Metal, false, 1.0f, 0.04f, 0.42f);

    // Bent/dangling broken robotic welder arm hanging sideways.
    emit(Vector3{-0.85f, 3.05f, -1.9f}, Vector3{0.24f, 1.25f, 0.24f},
         kWeldArmYellow, SurfaceKind::Metal, false, 1.0f, 0.48f, -0.58f);

    // 4. Scattered rubble & twisted metal debris along the damaged walls & edges.
    const Vector3 rubblePos[6] = {
        {1.35f, 0.34f, 0.25f},
        {2.05f, 0.28f, -0.45f},
        {-1.45f, 0.26f, 1.45f},
        {1.55f, 0.24f, 2.65f},
        {-1.85f, 0.30f, -2.55f},
        {0.55f, 0.20f, -3.05f},
    };
    const Vector3 rubbleSize[6] = {
        {1.15f, 0.55f, 0.95f},
        {0.85f, 0.48f, 1.25f},
        {0.95f, 0.42f, 0.88f},
        {0.78f, 0.38f, 0.72f},
        {1.05f, 0.52f, 0.92f},
        {0.92f, 0.32f, 0.66f},
    };
    for (int i = 0; i < 6; ++i) {
        emit(rubblePos[i], rubbleSize[i], (i % 2 == 0) ? kRubbleGrey : kScorchChar,
             (i % 2 == 0) ? SurfaceKind::Concrete : SurfaceKind::Metal,
             false, 1.0f, 0.14f * static_cast<float>(i - 2),
             0.18f * static_cast<float>((i % 3) - 1));
    }

    // 5. Blinking red/amber warning beacons signaling facility damage.
    const float blink = std::sin(timeSec * 4.5f + bay.position.x * 0.1f);
    const bool pulseOn = blink > -0.15f;
    emit(Vector3{lx, 4.88f, kHalfLength - 0.55f}, Vector3{0.42f, 0.32f, 0.42f},
         pulseOn ? kDamageRedGlow : kScorchChar, SurfaceKind::Default,
         pulseOn, pulseOn ? 1.45f : 0.2f);
    emit(Vector3{lx, 4.95f, -kHalfLength + 0.55f}, Vector3{0.42f, 0.32f, 0.42f},
         !pulseOn ? kDamageAmberGlow : kScorchChar, SurfaceKind::Default,
         !pulseOn, !pulseOn ? 1.35f : 0.2f);
}

void RepairBaySystem::draw(const LightingSystem& lighting, const geom::Frustum* frustum,
                           float timeSec) const {
    for (size_t i = 0; i < bays_.size(); ++i) {
        const Bay& bay = bays_[i];
        if (frustum) {
            const Vector3 center{bay.position.x, bay.position.y + kOuterHeight * 0.5f,
                                 bay.position.z};
            if (!frustum->intersectsSphere(center, kHalfLength + 4.5f)) continue;
        }
        const bool activeRepair =
            (cycleState_ == CycleState::Repairing && activeBayIndex_ == static_cast<int>(i));
        if (bay.damaged) {
            drawDamagedBay3D(bay, lighting, timeSec);
        } else {
            drawOperationalBay3D(bay, lighting, timeSec, activeRepair);
        }
    }
}

void RepairBaySystem::drawEffects(float timeSec) const {
    // 1. Holographic scanning beam + welding sparks during active 5-second repair cycle.
    if (cycleState_ == CycleState::Repairing && activeBayIndex_ >= 0 &&
        activeBayIndex_ < static_cast<int>(bays_.size())) {
        const Bay& bay = bays_[static_cast<size_t>(activeBayIndex_)];
        const float sweep = std::sin(timeSec * 4.2f) * 1.45f;
        const float scanY = 0.6f + (std::sin(timeSec * 3.1f) * 0.5f + 0.5f) * 2.8f;

        // Horizontal holographic scan ring sweeping up & down the player mech.
        const Vector3 p0 = bayLocalToWorld(bay, Vector3{-1.35f, scanY, sweep - 0.55f});
        const Vector3 p1 = bayLocalToWorld(bay, Vector3{1.35f, scanY, sweep - 0.55f});
        const Vector3 p2 = bayLocalToWorld(bay, Vector3{1.35f, scanY, sweep + 0.55f});
        const Vector3 p3 = bayLocalToWorld(bay, Vector3{-1.35f, scanY, sweep + 0.55f});
        DrawLine3D(p0, p1, kCyanGlow);
        DrawLine3D(p1, p2, kCyanGlow);
        DrawLine3D(p2, p3, kCyanGlow);
        DrawLine3D(p3, p0, kCyanGlow);

        // Twin welder laser beams from overhead arms down to the mech torso/limbs.
        for (int side = -1; side <= 1; side += 2) {
            const float fSide = static_cast<float>(side);
            const Vector3 tip = bayLocalToWorld(
                bay, Vector3{fSide * 0.96f, kPortalClearH - 1.15f,
                             fSide * 0.55f + std::sin(timeSec * 5.2f) * 0.45f * fSide});
            const Vector3 target = bayLocalToWorld(
                bay, Vector3{fSide * 0.45f, 1.35f + std::sin(timeSec * 8.5f + fSide) * 0.85f,
                             std::cos(timeSec * 6.4f + fSide) * 0.45f});
            DrawLine3D(tip, target, Color{125, 255, 232, 235});
            DrawSphere(target, 0.14f + 0.05f * std::sin(timeSec * 28.0f),
                       Color{255, 240, 175, 220});
        }
    }

    // 2. Subtle intermittent electrical sparks on damaged bays.
    for (const Bay& bay : bays_) {
        if (!bay.damaged) continue;
        const float phase = std::fmod(timeSec * 2.3f + bay.position.x * 0.07f, 1.0f);
        if (phase > 0.24f) continue;
        const Vector3 origin = bayLocalToWorld(bay, Vector3{-0.85f, 2.55f, -1.9f});
        for (int s = 0; s < 4; ++s) {
            const float a = static_cast<float>(s) * 1.57f + timeSec * 12.0f;
            const Vector3 end{
                origin.x + std::cos(a) * (0.45f + phase * 1.6f),
                origin.y - 0.35f - phase * 2.2f,
                origin.z + std::sin(a) * (0.45f + phase * 1.6f),
            };
            DrawLine3D(origin, end, Color{255, 210, 110, 220});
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
