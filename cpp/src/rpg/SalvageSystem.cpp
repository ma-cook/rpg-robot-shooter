#include "rpg/SalvageSystem.hpp"

#include <algorithm>
#include <cmath>

#include "world/Arena.hpp"
#include "world/DebrisSystem.hpp"
#include "world/LightingSystem.hpp"

namespace {
constexpr float kGravity = 22.0f;
constexpr float kTipGravity = 5.4f;
constexpr float kMaxFallPitch = PI * 0.485f;
constexpr float kExplosionDebrisSize = 0.72f;
constexpr int kExplosionDebrisCount = 16;

float surfaceFloorAt(const Vector3& pos, const Arena* arena) {
    if (arena == nullptr) return pos.y < -0.5f ? -12.0f : 0.0f;
    float y = arena->basementGroundHeight(pos, pos.y, 1.5f, nullptr);
    if (pos.y >= -0.45f && !arena->inBasementRampOpening(pos.x, pos.z, 0.35f)) {
        const float hill = arena->hillGroundHeight(pos);
        if (hill > 1e-4f) y = std::max(y, hill);
    }
    return y;
}
}  // namespace

const char* SalvageSystem::pieceLabel(PieceKind kind) {
    switch (kind) {
        case PieceKind::FallenBody: return "FALLEN ROBOT";
        case PieceKind::Legs:       return "FALLEN LEGS";
        case PieceKind::ArmLeft:
        case PieceKind::ArmRight:   return "DETACHED ARM";
    }
    return "WRECKAGE";
}

void SalvageSystem::spawnFromRobot(const AIRobot& robot, const Arena* arena,
                                   DebrisSystem* debris, LightingSystem* lighting) {
    // Avoid duplicating wreckage if death callback fires twice.
    for (const SalvageWreck& existing : wrecks_) {
        if (existing.owner == &robot) return;
    }

    RobotDeathCause cause = robot.deathCause();
    if (cause == RobotDeathCause::None) {
        cause = robot.parts[static_cast<int>(RobotPart::Head)].destroyed
                    ? RobotDeathCause::HeadDestroyed
                    : RobotDeathCause::TorsoExploded;
    }

    const size_t wreckIdx = wrecks_.size();
    SalvageWreck wreck;
    wreck.owner = &robot;
    wreck.deathCause = cause;
    wreck.scrapRemaining = (cause == RobotDeathCause::HeadDestroyed)
                               ? Inventory::kHeadKillScrapTons
                               : Inventory::kTorsoExplosionScrapTons;
    wreck.collected = false;
    wrecks_.push_back(wreck);

    const RobotBuild& b = robot.build();
    const float scaleRatio = std::max(0.8f, b.topHeight / 7.37f);

    if (cause == RobotDeathCause::HeadDestroyed) {
        // Head shot: spark burst at the shattered head, while the intact
        // headless chassis tips stiffly over onto the ground.
        const Vector3 headPos = robot.rig.headCenterWorld();
        if (debris != nullptr) {
            debris->spawnBurst(headPos, 0.45f * scaleRatio, 6, PieceType::Count);
        }
        if (lighting != nullptr) {
            lighting->registerPointLight(headPos, Vector3{1.0f, 0.65f, 0.25f},
                                         8.0f, 12.0f, false, 0, false, 0.28f);
        }

        SalvagePiece body;
        body.wreckIndex = wreckIdx;
        body.kind = PieceKind::FallenBody;
        body.position = robot.position;
        body.yaw = robot.yaw;
        body.fallPitch = 0.04f;
        body.fallAngularVel = 0.45f;
        body.fallSign = 1.0f;  // topples forward onto the ground
        body.restRadius = b.torsoTopDepth * 0.55f;
        body.settled = false;
        pieces_.push_back(body);
        return;
    }

    // Torso destroyed: fiery explosion rips apart the center torso, the legs
    // topple to the ground, and any surviving arms fling outward through the air.
    const Vector3 torsoPos =
        Vector3Add(robot.position, Vector3{0.0f, b.torsoTopY, 0.0f});
    if (debris != nullptr) {
        debris->spawnBurst(torsoPos, kExplosionDebrisSize * scaleRatio,
                           kExplosionDebrisCount, PieceType::Count);
    }
    if (lighting != nullptr) {
        lighting->registerPointLight(torsoPos, Vector3{1.0f, 0.42f, 0.12f},
                                     18.0f, 22.0f * scaleRatio, false, 0, false, 0.48f);
    }
    flashes_.push_back(ExplosionFlash{torsoPos, 0.0f, 0.45f, 4.4f * scaleRatio});

    // 1. Fallen legs + pelvis toppling right where the robot stood.
    {
        SalvagePiece legs;
        legs.wreckIndex = wreckIdx;
        legs.kind = PieceKind::Legs;
        legs.position = robot.position;
        legs.yaw = robot.rig.pelvisYaw;
        legs.fallPitch = 0.05f;
        legs.fallAngularVel = 0.65f;
        legs.fallSign = (wreckIdx % 2 == 0) ? 1.0f : -1.0f;
        legs.restRadius = b.thighWidth * 0.65f;
        legs.settled = false;
        pieces_.push_back(legs);
    }

    // 2. Surviving arms flung outward from the exploding torso.
    const float cosY = std::cos(robot.yaw);
    const float sinY = std::sin(robot.yaw);
    const Vector3 rightVec{cosY, 0.0f, -sinY};
    const Vector3 fwdVec{sinY, 0.0f, cosY};
    for (const bool left : {true, false}) {
        if (robot.rig.armDestroyed[left ? 0 : 1]) continue;
        const float side = left ? -1.0f : 1.0f;
        const Vector3 startPos = robot.rig.armBurstPoint(left);
        // Strong lateral + slight forward/backward fling away from torso blast.
        const float lateralSpeed = (10.5f + static_cast<float>((wreckIdx * 3 + (left ? 1 : 2)) % 5)) *
                                   std::min(1.5f, scaleRatio);
        const float fwdSpeed = (left ? 3.2f : -2.6f) * std::min(1.4f, scaleRatio);
        const float upSpeed = (8.2f + (left ? 1.4f : 0.4f)) * std::min(1.35f, scaleRatio);

        SalvagePiece arm;
        arm.wreckIndex = wreckIdx;
        arm.kind = left ? PieceKind::ArmLeft : PieceKind::ArmRight;
        arm.position = startPos;
        arm.velocity = Vector3{
            rightVec.x * side * lateralSpeed + fwdVec.x * fwdSpeed,
            upSpeed,
            rightVec.z * side * lateralSpeed + fwdVec.z * fwdSpeed,
        };
        arm.rotation = Vector3{0.0f, robot.yaw, 0.0f};
        arm.spin = Vector3{side * 5.2f, left ? 3.8f : -4.4f, -side * 6.0f};
        arm.yaw = robot.yaw;
        arm.restRadius = std::max(0.35f, b.upperArmWidth * 0.65f);
        arm.settled = false;
        pieces_.push_back(arm);
    }
    (void)arena;
}

void SalvageSystem::update(float dt, const Arena* arena) {
    if (dt <= 0.0f) return;

    for (SalvagePiece& p : pieces_) {
        if (p.settled) continue;

        if (p.kind == PieceKind::FallenBody || p.kind == PieceKind::Legs) {
            // Keep base resting on the local ground while tipping over.
            const float groundY = surfaceFloorAt(p.position, arena);
            if (p.position.y > groundY) {
                p.velocity.y -= kGravity * dt;
                p.position.y = std::max(groundY, p.position.y + p.velocity.y * dt);
                if (p.position.y <= groundY) p.velocity.y = 0.0f;
            } else {
                p.position.y = groundY;
            }

            // Gravity-accelerated topple until slamming flat onto the ground.
            const float sinTilt = std::max(0.18f, std::fabs(std::sin(p.fallPitch)));
            p.fallAngularVel += kTipGravity * sinTilt * dt;
            p.fallPitch += p.fallSign * p.fallAngularVel * dt;
            if (std::fabs(p.fallPitch) >= kMaxFallPitch) {
                p.fallPitch = p.fallSign * kMaxFallPitch;
                if (p.fallAngularVel > 1.35f) {
                    // Heavy metallic bounce on impact.
                    p.fallAngularVel = -p.fallAngularVel * 0.24f;
                } else if (std::fabs(p.fallAngularVel) < 0.35f &&
                           p.position.y <= groundY + 0.02f) {
                    p.fallAngularVel = 0.0f;
                    p.settled = true;
                }
            }
            continue;
        }

        // Flung arms: ballistic arc, tumble spin, ground bounce, and slide settle.
        p.velocity.y -= kGravity * dt;
        p.position = Vector3Add(p.position, Vector3Scale(p.velocity, dt));
        p.rotation = Vector3Add(p.rotation, Vector3Scale(p.spin, dt));

        // Clamp inside arena walls if present.
        if (arena != nullptr) {
            const float limit = arena->size() * 0.5f - Arena::kWallThickness - p.restRadius;
            if (p.position.x < -limit) { p.position.x = -limit; p.velocity.x *= -0.4f; }
            if (p.position.x >  limit) { p.position.x =  limit; p.velocity.x *= -0.4f; }
            if (p.position.z < -limit) { p.position.z = -limit; p.velocity.z *= -0.4f; }
            if (p.position.z >  limit) { p.position.z =  limit; p.velocity.z *= -0.4f; }
        }

        const float floorY = surfaceFloorAt(p.position, arena);
        if (p.position.y < floorY + p.restRadius) {
            p.position.y = floorY + p.restRadius;
            if (p.velocity.y < -1.8f) {
                p.velocity.y *= -0.34f;
                p.velocity.x *= 0.55f;
                p.velocity.z *= 0.55f;
                p.spin = Vector3Scale(p.spin, 0.45f);
            } else {
                p.velocity.y = 0.0f;
                p.velocity.x *= std::exp(-8.0f * dt);
                p.velocity.z *= std::exp(-8.0f * dt);
                p.spin = Vector3Scale(p.spin, std::exp(-10.0f * dt));
                // Level the arm flat along the ground as it settles.
                if (Vector3LengthSqr(p.velocity) < 0.04f) {
                    p.velocity = Vector3{};
                    p.spin = Vector3{};
                    p.rotation.x = 0.0f;
                    p.settled = true;
                }
            }
        }
    }

    for (size_t i = flashes_.size(); i-- > 0;) {
        flashes_[i].age += dt;
        if (flashes_[i].age >= flashes_[i].duration) {
            flashes_.erase(flashes_.begin() + static_cast<long>(i));
        }
    }
}

Vector3 SalvageSystem::pieceInteractPos(const SalvagePiece& piece) const {
    if (piece.wreckIndex >= wrecks_.size() || wrecks_[piece.wreckIndex].owner == nullptr) {
        return piece.position;
    }
    const RobotBuild& b = wrecks_[piece.wreckIndex].owner->build();
    if (piece.kind == PieceKind::FallenBody) {
        // Center of the fallen torso lying along the fall direction.
        const float horiz = b.torsoTopY * 0.55f * std::sin(piece.fallPitch);
        const float vert = std::max(0.6f, b.torsoTopY * 0.55f * std::cos(piece.fallPitch));
        return Vector3{
            piece.position.x + std::sin(piece.yaw) * horiz,
            piece.position.y + vert,
            piece.position.z + std::cos(piece.yaw) * horiz,
        };
    }
    if (piece.kind == PieceKind::Legs) {
        const float horiz = b.legHeight * 0.55f * std::sin(piece.fallPitch);
        const float vert = std::max(0.5f, b.legHeight * 0.55f * std::cos(piece.fallPitch));
        return Vector3{
            piece.position.x + std::sin(piece.yaw) * horiz,
            piece.position.y + vert,
            piece.position.z + std::cos(piece.yaw) * horiz,
        };
    }
    return piece.position;
}

std::optional<SalvageSystem::ExamineTarget> SalvageSystem::findExamineTarget(
    const Vector3& playerPos, const Vector3& cameraPos,
    const Vector3& cameraDir) const {
    const Vector3 lookDir = Vector3LengthSqr(cameraDir) > 1e-6f
                                ? Vector3Normalize(cameraDir)
                                : Vector3{0.0f, 0.0f, 1.0f};
    std::optional<ExamineTarget> best;
    float bestScore = 1e30f;

    for (size_t i = 0; i < pieces_.size(); ++i) {
        const SalvagePiece& piece = pieces_[i];
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];
        if (wreck.collected || wreck.scrapRemaining <= 1e-4f) continue;

        const Vector3 worldPos = pieceInteractPos(piece);
        // Horizontal + modest vertical distance check so towering mechs can
        // examine pieces lying at their feet comfortably.
        const float dx = worldPos.x - playerPos.x;
        const float dz = worldPos.z - playerPos.z;
        const float dy = (worldPos.y - playerPos.y) * 0.5f;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > kExamineRange) continue;

        // Prefer pieces near the center of the player's view, while still
        // allowing close-by pieces at the player's feet to be examined easily.
        Vector3 toPiece = Vector3Subtract(worldPos, cameraPos);
        const float camDist = Vector3Length(toPiece);
        float alignPenalty = 0.0f;
        if (camDist > 1e-4f) {
            const float dot = Vector3DotProduct(Vector3Scale(toPiece, 1.0f / camDist), lookDir);
            alignPenalty = (1.0f - std::clamp(dot, -1.0f, 1.0f)) * 4.0f;
        }
        const float score = dist + alignPenalty;
        if (score < bestScore) {
            bestScore = score;
            best = ExamineTarget{piece.wreckIndex, i, worldPos, piece.kind,
                                 wreck.scrapRemaining, dist};
        }
    }
    return best;
}

float SalvageSystem::examine(const ExamineTarget& target, Inventory& inventory,
                             std::string* messageOut) {
    if (target.wreckIndex >= wrecks_.size()) return 0.0f;
    SalvageWreck& wreck = wrecks_[target.wreckIndex];
    if (wreck.collected || wreck.scrapRemaining <= 1e-4f) return 0.0f;

    const float added = inventory.addItem(ItemId::ScrapMetal, wreck.scrapRemaining);
    if (added <= 1e-4f) {
        if (messageOut != nullptr) {
            *messageOut = TextFormat("CARGO FULL (%.1f / %.1f TONS)",
                                     inventory.totalWeightTons(),
                                     Inventory::kMaxWeightTons);
        }
        return 0.0f;
    }

    wreck.scrapRemaining = std::max(0.0f, wreck.scrapRemaining - added);
    if (wreck.scrapRemaining <= 1e-3f) {
        wreck.scrapRemaining = 0.0f;
        wreck.collected = true;
    }
    if (messageOut != nullptr) {
        *messageOut = TextFormat("+%.1ft SCRAP METAL (%.1f / %.1ft)",
                                 added, inventory.totalWeightTons(),
                                 Inventory::kMaxWeightTons);
    }
    return added;
}

void SalvageSystem::draw(const geom::Frustum* frustum) const {
    for (const SalvagePiece& piece : pieces_) {
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const AIRobot* owner = wrecks_[piece.wreckIndex].owner;
        if (owner == nullptr) continue;

        const Vector3 center = pieceInteractPos(piece);
        const float boundR = piece.kind == PieceKind::FallenBody
                                 ? owner->build().topHeight
                                 : owner->build().legHeight * 1.4f;
        if (frustum != nullptr && !frustum->intersectsSphere(center, boundR)) continue;

        switch (piece.kind) {
            case PieceKind::FallenBody:
                owner->rig.drawFallenBody(piece.position, piece.yaw, piece.fallPitch,
                                          /*omitHead=*/true);
                break;
            case PieceKind::Legs:
                owner->rig.drawDetachedLegs(piece.position, piece.yaw, piece.fallPitch);
                break;
            case PieceKind::ArmLeft:
                owner->rig.drawDetachedArm(piece.position, piece.rotation, true);
                break;
            case PieceKind::ArmRight:
                owner->rig.drawDetachedArm(piece.position, piece.rotation, false);
                break;
        }
    }
}

void SalvageSystem::clear() {
    wrecks_.clear();
    pieces_.clear();
    flashes_.clear();
}

void SalvageSystem::restoreState(std::vector<SalvageWreck> wrecks,
                                 std::vector<SalvagePiece> pieces) {
    wrecks_ = std::move(wrecks);
    pieces_ = std::move(pieces);
    flashes_.clear();
}

void SalvageSystem::drawEffects(const Vector3& playerPos, float timeSec) const {
    if (flashes_.empty() && pieces_.empty()) return;

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();

    // 1. Torso explosion expanding fireballs.
    for (const ExplosionFlash& flash : flashes_) {
        const float t = std::clamp(flash.age / flash.duration, 0.0f, 1.0f);
        const float r = flash.maxRadius * (0.25f + 0.75f * std::sqrt(t));
        const unsigned char alpha =
            static_cast<unsigned char>(210.0f * (1.0f - t) * (1.0f - t));
        DrawSphere(flash.position, r, Color{255, 120, 35, alpha});
        DrawSphere(flash.position, r * 0.55f, Color{255, 235, 160, alpha});
    }

    // 2. Subtle pulsing salvage beacon above uncollected wreckage pieces nearby
    //    so flung arms and fallen bodies stay readable in the dark city.
    const float pulse = 0.65f + 0.35f * std::sin(timeSec * 4.5f);
    for (const SalvagePiece& piece : pieces_) {
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];
        if (wreck.collected || wreck.scrapRemaining <= 1e-4f) continue;

        const Vector3 pos = pieceInteractPos(piece);
        if (Vector3DistanceSqr(playerPos, pos) > 36.0f * 36.0f) continue;

        const Vector3 beaconPos{pos.x, pos.y + 0.72f + 0.14f * pulse, pos.z};
        const unsigned char a = static_cast<unsigned char>(155.0f * pulse);
        const Color col = wreck.deathCause == RobotDeathCause::HeadDestroyed
                              ? Color{120, 235, 255, a}
                              : Color{245, 178, 76, a};
        DrawCube(beaconPos, 0.26f, 0.26f, 0.26f, col);
        DrawSphere(beaconPos, 0.34f * pulse, Fade(col, 0.45f));
    }

    rlEnableDepthMask();
    EndBlendMode();
}
