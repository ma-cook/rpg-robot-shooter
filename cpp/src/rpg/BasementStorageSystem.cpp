#include "rpg/BasementStorageSystem.hpp"

#include <algorithm>
#include <cmath>

#include "core/Input.hpp"
#include "ui/ScrapIcon.hpp"
#include "world/BuildingFactory.hpp"

namespace {
constexpr Color kBg{11, 15, 22, 238};
constexpr Color kHeaderBg{18, 26, 38, 245};
constexpr Color kBorder{242, 182, 74, 215};
constexpr Color kTitleText{250, 206, 110, 255};
constexpr Color kBodyText{230, 237, 243, 240};
constexpr Color kMutedText{156, 172, 190, 200};
constexpr Color kSlotBg{18, 23, 33, 220};
constexpr Color kSlotFilledBg{28, 36, 48, 238};
constexpr Color kSlotHoverBg{36, 48, 66, 245};
constexpr Color kSlotBorder{242, 182, 74, 86};
constexpr Color kTrackBg{8, 11, 16, 210};
constexpr Color kWeightOk{100, 220, 175, 240};
constexpr Color kWeightWarn{245, 180, 65, 240};
constexpr Color kWeightFull{245, 85, 80, 245};

void drawContainerItemIcon(ItemId id, float x, float y, float sz) {
    const Color acc = Inventory::itemDef(id).accent;
    switch (id) {
        case ItemId::ScrapMetal:           ui::drawScrapMetalIcon(x, y, sz); break;
        case ItemId::Steel:                ui::drawSteelIcon(x, y, sz); break;
        case ItemId::LaserPistol:          ui::drawPistolIcon(x, y, sz, WHITE); break;
        case ItemId::LaserPistolMk2:
        case ItemId::LaserPistolT2:        ui::drawPistolIcon(x, y, sz, acc); break;
        case ItemId::LaserRifle:           ui::drawRifleIcon(x, y, sz, WHITE); break;
        case ItemId::LaserRifleMk2:
        case ItemId::LaserRifleT2:         ui::drawRifleIcon(x, y, sz, acc); break;
        case ItemId::ShoulderRocketPod:    ui::drawRocketPodIcon(x, y, sz, WHITE); break;
        case ItemId::ShoulderRocketPodMk2:
        case ItemId::ShoulderRocketPodT2:  ui::drawRocketPodIcon(x, y, sz, acc); break;
        case ItemId::ShoulderMissilePod:   ui::drawMissilePodIcon(x, y, sz); break;
        case ItemId::ShoulderMissilePodT2: ui::drawMissilePodIcon(x, y, sz, acc); break;
        case ItemId::PartHead:
        case ItemId::PartHeadT2:
        case ItemId::PartHeadSR1:
        case ItemId::PartHeadSR1T2:        ui::drawMechPartIcon(0, x, y, sz, acc); break;
        case ItemId::PartTorso:
        case ItemId::PartTorsoT2:
        case ItemId::PartTorsoSR1:
        case ItemId::PartTorsoSR1T2:       ui::drawMechPartIcon(1, x, y, sz, acc); break;
        case ItemId::PartArm:
        case ItemId::PartArmT2:
        case ItemId::PartArmSR1:
        case ItemId::PartArmSR1T2:         ui::drawMechPartIcon(2, x, y, sz, acc); break;
        case ItemId::PartLeg:
        case ItemId::PartLegT2:
        case ItemId::PartLegSR1:
        case ItemId::PartLegSR1T2:         ui::drawMechPartIcon(3, x, y, sz, acc); break;
        case ItemId::PartReactor:
        case ItemId::PartReactorT2:        ui::drawMechPartIcon(4, x, y, sz, acc); break;
        case ItemId::PartJumpJets:
        case ItemId::PartJumpJetsT2:
        case ItemId::PartJumpJetsSR1:
        case ItemId::PartJumpJetsSR1T2:    ui::drawMechPartIcon(5, x, y, sz, acc); break;
        case ItemId::PartDashSR2:
        case ItemId::PartDashSR1:
        case ItemId::PartDashSR2T2:
        case ItemId::PartDashSR1T2:        ui::drawMechPartIcon(6, x, y, sz, acc); break;
        case ItemId::None:                 break;
    }
}
}  // namespace

void BasementStorageSystem::configure(const BasementSpec& basement) {
    enabled_ = basement.enabled && basement.hasStorageSideRoom;
    floorY_ = basement.floorY;
    openContainerIdx_ = -1;
    statusMsg_.clear();
    statusError_ = false;
    cacheBuilt_ = false;
    staticCache_.reset();
    if (!enabled_) return;

    const float rackMaxX = basement.storageRoomMaxX - 6.0f;  // -106
    const float southZ = basement.storageRoomMinZ + 4.75f;   // 62.75
    const float northZ = basement.storageRoomMaxZ - 4.75f;   // 141.25
    const float shelfY = floorY_ + 0.78f;

    int idx = 0;
    for (int side = 0; side < 2; ++side) {
        const bool northWall = (side == 1);
        const float zc = northWall ? northZ : southZ;
        const float interactZ = northWall ? (zc - 5.2f) : (zc + 5.2f);
        for (int b = 0; b < kContainersPerWall; ++b) {
            // 4 x 12u bays centered at x = -114, -126, -138, -150.
            const float xc = rackMaxX - 8.0f - static_cast<float>(b) * 12.0f;
            ContainerUnit& u = containers_[static_cast<size_t>(idx)];
            u.index = idx;
            u.northWall = northWall;
            u.position = Vector3{xc, shelfY, zc};
            u.interactPos = Vector3{xc, floorY_, interactZ};
            u.storage.clear();
            // Seed 1.0 ton of Steel (2x scrap value) in every basement storage container.
            u.storage.addItem(ItemId::Steel, 1.0f);
            ++idx;
        }
    }
}

void BasementStorageSystem::resetAll() {
    for (ContainerUnit& u : containers_) {
        u.storage.clear();
    }
    closeModal();
}

BasementStorageSystem::PromptInfo BasementStorageSystem::queryPrompt(
    const Vector3& playerPos, const Vector3& cameraPos,
    const Vector3& cameraDir) const {
    PromptInfo info{};
    if (!enabled_) return info;
    if (std::fabs(playerPos.y - floorY_) > 5.0f) return info;

    const Vector3 look = Vector3LengthSqr(cameraDir) > 1e-6f
                             ? Vector3Normalize(cameraDir)
                             : Vector3{0.0f, 0.0f, 1.0f};
    int bestIdx = -1;
    float bestScore = 1e30f;

    for (const ContainerUnit& u : containers_) {
        const float dist = Vector3Distance(playerPos, u.interactPos);
        if (dist > kInteractRange) continue;
        const Vector3 toBox = Vector3Subtract(
            Vector3Add(u.position, Vector3{0.0f, 2.0f, 0.0f}), cameraPos);
        const float camDist = Vector3Length(toBox);
        float alignPenalty = 0.0f;
        if (camDist > 1e-4f) {
            const float dot = Vector3DotProduct(Vector3Scale(toBox, 1.0f / camDist), look);
            alignPenalty = (1.0f - std::clamp(dot, -1.0f, 1.0f)) * 5.0f;
        }
        const float score = dist + alignPenalty;
        if (score < bestScore) {
            bestScore = score;
            bestIdx = u.index;
        }
    }

    if (bestIdx >= 0) {
        const ContainerUnit& u = containers_[static_cast<size_t>(bestIdx)];
        info.visible = true;
        info.containerIndex = bestIdx;
        info.text = TextFormat(
            "[E] OPEN STORAGE CONTAINER #%02d  (%.1f / %.1ft | %d/%d SLOTS)",
            bestIdx + 1, u.storage.totalWeightTons(), Inventory::kMaxWeightTons,
            u.storage.usedSlotCount(), Inventory::kSlotCount);
    }
    return info;
}

void BasementStorageSystem::openContainer(int index) {
    if (!enabled_ || index < 0 || index >= kContainerCount) return;
    openContainerIdx_ = index;
    statusMsg_ = "CLICK ANY ITEM IN CARGO OR STORAGE TO TRANSFER";
    statusError_ = false;
}

void BasementStorageSystem::closeModal() {
    openContainerIdx_ = -1;
    statusMsg_.clear();
    statusError_ = false;
}

bool BasementStorageSystem::transferSlotBetween(Inventory& src, int srcSlotIdx, Inventory& dst,
                                                const char* dstName, std::string* messageOut) {
    const int head = src.resolveHeadSlot(srcSlotIdx);
    if (head < 0) return false;
    const InventorySlot slot = src.slots()[static_cast<size_t>(head)];
    if (slot.empty()) return false;

    const ItemDef& def = Inventory::itemDef(slot.id);
    if (slot.id == ItemId::ScrapMetal || slot.id == ItemId::Steel) {
        const float moved = dst.addItem(slot.id, slot.weightTons);
        if (moved <= 1e-4f) {
            if (messageOut) {
                *messageOut = TextFormat("%s FULL (%.1f / %.1ft)", dstName,
                                         dst.totalWeightTons(), Inventory::kMaxWeightTons);
            }
            return false;
        }
        const float rem = slot.weightTons - moved;
        if (rem <= 1e-3f) {
            src.clearSlot(head);
        } else {
            src.setSlot(head, slot.id, rem, -1);
        }
        if (messageOut) {
            *messageOut = TextFormat("MOVED %.2ft %s -> %s", moved, def.shortLabel, dstName);
        }
        return true;
    }

    // Discrete weapon or multi-slot mech part (atomic all-or-nothing move).
    if (!dst.canFitItem(slot.id)) {
        if (messageOut) {
            *messageOut = TextFormat("%s NEEDS %d SLOT%s & %.1ft FOR %s", dstName,
                                     def.slotCost, def.slotCost == 1 ? "" : "S",
                                     def.unitWeightTons, def.name);
        }
        return false;
    }
    const float added = dst.addItem(slot.id, def.unitWeightTons);
    if (added <= 1e-4f) return false;
    src.clearSlot(head);
    if (messageOut) {
        *messageOut = TextFormat("MOVED %s (%.1ft | %d SLOT%s) -> %s",
                                 def.name, added, def.slotCost,
                                 def.slotCost == 1 ? "" : "S", dstName);
    }
    return true;
}

bool BasementStorageSystem::transferFromPlayer(int containerIdx, int playerInvSlot,
                                               Inventory& playerInventory,
                                               std::string* messageOut) {
    if (!enabled_ || containerIdx < 0 || containerIdx >= kContainerCount) return false;
    const char* label = TextFormat("CONTAINER #%02d", containerIdx + 1);
    return transferSlotBetween(playerInventory, playerInvSlot,
                               containers_[static_cast<size_t>(containerIdx)].storage,
                               label, messageOut);
}

bool BasementStorageSystem::transferToPlayer(int containerIdx, int containerSlot,
                                             Inventory& playerInventory,
                                             std::string* messageOut) {
    if (!enabled_ || containerIdx < 0 || containerIdx >= kContainerCount) return false;
    return transferSlotBetween(containers_[static_cast<size_t>(containerIdx)].storage,
                               containerSlot, playerInventory, "CARGO", messageOut);
}

BasementStorageSystem::Layout BasementStorageSystem::computeLayout() const {
    Layout lay{};
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    constexpr float kPanelW = 340.0f;
    constexpr float kHeaderH = 44.0f;
    constexpr float kWeightH = 44.0f;
    constexpr float kFooterH = 44.0f;
    constexpr float kPad = 12.0f;
    constexpr int kCols = 2;
    constexpr int kRows = 5;
    constexpr float kGap = 8.0f;
    constexpr float kSlotH = 54.0f;
    const float gridH = static_cast<float>(kRows) * kSlotH +
                        static_cast<float>(kRows - 1) * kGap;
    const float panelH = kHeaderH + kWeightH + gridH + kFooterH + kPad * 2.0f;
    // Sit neatly beside the right-hand Cargo Inventory overlay (width 304 + 16 margin).
    const float panelX = std::max(24.0f, sw - 336.0f - kPanelW - 18.0f);
    const float maxBottom = sh - 180.0f;
    const float panelY = std::max(16.0f, std::min((sh - panelH) * 0.5f, maxBottom - panelH));

    lay.panel = Rectangle{panelX, panelY, kPanelW, panelH};
    lay.closeBtn = Rectangle{panelX + kPanelW - 86.0f, panelY + 9.0f, 74.0f, 26.0f};

    const float gridX = panelX + kPad;
    const float gridY = panelY + kHeaderH + kWeightH + 6.0f;
    const float slotW = (kPanelW - kPad * 2.0f - kGap) / static_cast<float>(kCols);
    for (int i = 0; i < Inventory::kSlotCount; ++i) {
        const int col = i % kCols;
        const int row = i / kCols;
        lay.slots[i] = Rectangle{gridX + static_cast<float>(col) * (slotW + kGap),
                                 gridY + static_cast<float>(row) * (kSlotH + kGap),
                                 slotW, kSlotH};
    }
    return lay;
}

int BasementStorageSystem::hitTestContainerSlot(const Layout& lay, Vector2 mouse) const {
    if (!isModalOpen()) return -1;
    const Inventory& st = containers_[static_cast<size_t>(openContainerIdx_)].storage;
    for (int i = 0; i < Inventory::kSlotCount; ++i) {
        if (CheckCollisionPointRec(mouse, lay.slots[i])) {
            const int head = st.resolveHeadSlot(i);
            return head >= 0 ? head : i;
        }
    }
    return -1;
}

void BasementStorageSystem::updateUi(Inventory& playerInventory, std::string* messageOut) {
    if (!isModalOpen()) return;
    if (InputManager::uiBackPressed()) {
        closeModal();
        return;
    }

    const Layout lay = computeLayout();
    const Vector2 mouse = GetMousePosition();
    if (InputManager::uiConfirmPressed()) {
        if (CheckCollisionPointRec(mouse, lay.closeBtn)) {
            closeModal();
            return;
        }
        // 1. Clicking any filled slot in the Storage Container -> move to Player Cargo!
        const int cSlot = hitTestContainerSlot(lay, mouse);
        if (cSlot >= 0) {
            std::string msg;
            const bool ok = transferToPlayer(openContainerIdx_, cSlot, playerInventory, &msg);
            if (!msg.empty()) {
                statusMsg_ = msg;
                statusError_ = !ok;
                if (messageOut) *messageOut = msg;
            }
            return;
        }
        // 2. Clicking any filled slot in Player Cargo Inventory -> store in Container!
        const int pSlot = playerInventory.hitTestSlot(mouse);
        if (pSlot >= 0) {
            std::string msg;
            const bool ok = transferFromPlayer(openContainerIdx_, pSlot, playerInventory, &msg);
            if (!msg.empty()) {
                statusMsg_ = msg;
                statusError_ = !ok;
                if (messageOut) *messageOut = msg;
            }
            return;
        }
    }
}

void BasementStorageSystem::prewarmDrawCaches() const {
    if (!enabled_ || cacheBuilt_) return;
    const Color boxSteel  = ColorHex(0x2c3c4c);
    const Color boxTrim   = ColorHex(0x4e6276);
    const Color boxBumper = ColorHex(0x1e2630);
    const Color boxLatch  = ColorHex(0xd8a238);
    const Color upperCrate = ColorHex(0x3a4048);
    const Color upperTrim  = ColorHex(0x5c646e);

    BakedSurfaceBuffers buf;
    for (const ContainerUnit& u : containers_) {
        const float cx = u.position.x;
        const float cy = u.position.y;
        const float cz = u.position.z;
        const float faceSign = u.northWall ? -1.0f : 1.0f;
        const float frontZ = cz + faceSign * 3.24f;
        // Main heavy-gauge steel cargo container body + ISO top/bottom corner frames
        buf.appendBox(SurfaceKind::Metal, Vector3{cx, cy + 2.15f, cz},
                      Vector3{9.2f, 4.1f, 6.4f}, 0.0f, 0.0f, 0.0f, boxSteel);
        buf.appendBox(SurfaceKind::FacadeTrim, Vector3{cx, cy + 4.22f, cz},
                      Vector3{9.55f, 0.30f, 6.75f}, 0.0f, 0.0f, 0.0f, boxBumper);
        buf.appendBox(SurfaceKind::FacadeTrim, Vector3{cx, cy + 0.14f, cz},
                      Vector3{9.55f, 0.28f, 6.75f}, 0.0f, 0.0f, 0.0f, boxBumper);
        // 4 heavy vertical ISO corner castings + forklift pocket cutouts at base
        for (const float kx : {-4.55f, 4.55f}) {
            buf.appendBox(SurfaceKind::Metal, Vector3{cx + kx, cy + 2.15f, frontZ - faceSign * 0.12f},
                          Vector3{0.46f, 4.32f, 0.46f}, 0.0f, 0.0f, 0.0f, boxTrim);
        }
        for (const float fx : {-2.2f, 2.2f}) {
            buf.appendBox(SurfaceKind::Metal, Vector3{cx + fx, cy + 0.26f, frontZ + faceSign * 0.04f},
                          Vector3{1.15f, 0.34f, 0.18f}, 0.0f, 0.0f, 0.0f, boxBumper);
        }
        // Corrugated vertical door ribs + twin brass cargo locking bars & latch handles
        for (const float lx : {-3.35f, -2.0f, -0.52f, 0.52f, 2.0f, 3.35f}) {
            buf.appendBox(SurfaceKind::FacadeTrim, Vector3{cx + lx, cy + 2.15f, frontZ},
                          Vector3{0.24f, 3.55f, 0.16f}, 0.0f, 0.0f, 0.0f, boxTrim);
        }
        for (const float rodX : {-1.15f, 1.15f}) {
            buf.appendBox(SurfaceKind::Metal, Vector3{cx + rodX, cy + 2.10f, frontZ + faceSign * 0.08f},
                          Vector3{0.14f, 3.45f, 0.14f}, 0.0f, 0.0f, 0.0f, boxLatch);
            buf.appendBox(SurfaceKind::Metal, Vector3{cx + rodX, cy + 1.55f, frontZ + faceSign * 0.16f},
                          Vector3{0.55f, 0.22f, 0.16f}, 0.0f, 0.0f, 0.0f, boxLatch);
        }
        // Mid-tier heavy sealed supply container with corner braces & top ribs
        const float midY = floorY_ + 5.95f;
        buf.appendBox(SurfaceKind::Metal, Vector3{cx, midY + 2.0f, cz},
                      Vector3{8.8f, 3.85f, 6.2f}, 0.0f, 0.0f, 0.0f, upperCrate);
        buf.appendBox(SurfaceKind::FacadeTrim, Vector3{cx, midY + 3.92f, cz},
                      Vector3{9.15f, 0.24f, 6.45f}, 0.0f, 0.0f, 0.0f, upperTrim);
        for (const float mx : {-3.0f, 0.0f, 3.0f}) {
            buf.appendBox(SurfaceKind::FacadeTrim, Vector3{cx + mx, midY + 2.0f, cz + faceSign * 3.14f},
                          Vector3{0.28f, 3.35f, 0.14f}, 0.0f, 0.0f, 0.0f, boxBumper);
        }
        // Top-tier stacked armored cases with amber banding straps
        const float topY = floorY_ + 11.05f;
        for (const float tx : {-2.3f, 2.3f}) {
            buf.appendBox(SurfaceKind::Metal, Vector3{cx + tx, topY + 1.35f, cz},
                          Vector3{3.9f, 2.6f, 5.4f}, 0.0f, 0.0f, 0.0f, boxBumper);
            buf.appendBox(SurfaceKind::FacadeTrim, Vector3{cx + tx, topY + 1.35f, cz + faceSign * 2.72f},
                          Vector3{3.4f, 0.26f, 0.14f}, 0.0f, 0.0f, 0.0f, boxLatch);
        }
    }
    staticCache_ = std::make_unique<StaticCubeMeshCache>();
    uploadBakedSurfaceBuffers(buf, *staticCache_);
    cacheBuilt_ = true;
}

void BasementStorageSystem::drawWorld(const LightingSystem& lighting, float /*timeSec*/) const {
    if (!enabled_) return;
    if (!cacheBuilt_) prewarmDrawCaches();

    const Color amberLed   = ColorHex(0xf6aa38);
    const Color cyanLed    = ColorHex(0x48dcff);

    if (staticCache_) {
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (staticCache_->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(staticCache_->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }

    // Dynamic emissive status LEDs (amber = cargo stored, cyan = empty).
    for (const ContainerUnit& u : containers_) {
        const float cx = u.position.x;
        const float cy = u.position.y;
        const float cz = u.position.z;
        const float faceSign = u.northWall ? -1.0f : 1.0f;
        const bool hasCargo = u.storage.usedSlotCount() > 0;
        const float frontZ = cz + faceSign * 3.24f;
        lighting.drawCube(Vector3{cx, cy + 3.65f, frontZ + faceSign * 0.05f},
                          Vector3{4.6f, 0.26f, 0.12f}, hasCargo ? amberLed : cyanLed,
                          0.0f, true, 1.35f, 0.0f, 0.0f, SurfaceKind::Default);
    }
}

void BasementStorageSystem::drawEffects(float timeSec) const {
    if (!enabled_) return;
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    const float pulse = 0.70f + 0.30f * std::sin(timeSec * 3.2f);
    for (const ContainerUnit& u : containers_) {
        const float faceSign = u.northWall ? -1.0f : 1.0f;
        const bool hasCargo = u.storage.usedSlotCount() > 0;
        const Color c = hasCargo ? Color{255, 174, 58, 255} : Color{72, 220, 255, 255};
        const Vector3 beacon{u.position.x, u.position.y + 3.65f,
                             u.position.z + faceSign * 3.45f};
        DrawSphere(beacon, 0.24f * pulse, Fade(c, 0.55f * pulse));
    }
    rlEnableDepthMask();
    EndBlendMode();
}

void BasementStorageSystem::drawUi(const Inventory& /*playerInventory*/) const {
    if (!isModalOpen()) return;
    const ContainerUnit& unit = containers_[static_cast<size_t>(openContainerIdx_)];
    const Inventory& st = unit.storage;
    const Layout lay = computeLayout();
    const Vector2 mouse = GetMousePosition();

    constexpr float kHeaderH = 44.0f;
    constexpr float kPad = 12.0f;
    constexpr float kSlotH = 54.0f;

    DrawRectangleRec(lay.panel, kBg);
    DrawRectangleLinesEx(lay.panel, 1.6f, kBorder);

    // Header band
    DrawRectangleRec(Rectangle{lay.panel.x + 1.0f, lay.panel.y + 1.0f,
                               lay.panel.width - 2.0f, kHeaderH},
                     kHeaderBg);
    DrawLineEx(Vector2{lay.panel.x, lay.panel.y + kHeaderH},
               Vector2{lay.panel.x + lay.panel.width, lay.panel.y + kHeaderH},
               1.0f, kSlotBorder);
    DrawText(TextFormat("STORAGE #%02d (%s)", openContainerIdx_ + 1,
                        unit.northWall ? "NORTH RACK" : "SOUTH RACK"),
             static_cast<int>(lay.panel.x + kPad), static_cast<int>(lay.panel.y + 13.0f),
             14, kTitleText);

    const bool closeHov = CheckCollisionPointRec(mouse, lay.closeBtn);
    DrawRectangleRec(lay.closeBtn, closeHov ? Color{92, 38, 38, 240} : Color{48, 26, 28, 230});
    DrawRectangleLinesEx(lay.closeBtn, 1.0f, Color{240, 120, 110, 200});
    const char* clTxt = "CLOSE";
    DrawText(clTxt,
             static_cast<int>(lay.closeBtn.x + (lay.closeBtn.width - MeasureText(clTxt, 11)) * 0.5f),
             static_cast<int>(lay.closeBtn.y + 7.0f), 11, kBodyText);

    // Weight bar (0.0 .. 10.0 tons)
    const float weightY = lay.panel.y + kHeaderH + 8.0f;
    const float totalW = st.totalWeightTons();
    const float weightFrac = std::clamp(totalW / Inventory::kMaxWeightTons, 0.0f, 1.0f);
    const Color barColor = weightFrac >= 0.99f ? kWeightFull
                                               : (weightFrac >= 0.78f ? kWeightWarn : kWeightOk);
    DrawText("CONTAINER LOAD", static_cast<int>(lay.panel.x + kPad),
             static_cast<int>(weightY), 11, kMutedText);
    const char* wTxt = TextFormat("%.1f / %.1f TONS", totalW, Inventory::kMaxWeightTons);
    DrawText(wTxt, static_cast<int>(lay.panel.x + lay.panel.width - kPad - MeasureText(wTxt, 12)),
             static_cast<int>(weightY), 12, barColor);

    const Rectangle track{lay.panel.x + kPad, weightY + 18.0f, lay.panel.width - kPad * 2.0f, 10.0f};
    DrawRectangleRec(track, kTrackBg);
    DrawRectangleLinesEx(track, 1.0f, kSlotBorder);
    if (weightFrac > 0.005f) {
        DrawRectangleRec(Rectangle{track.x + 1.0f, track.y + 1.0f,
                                   (track.width - 2.0f) * weightFrac, track.height - 2.0f},
                         barColor);
    }

    // 10 container slots (2 columns x 5 rows)
    const int hoveredHead = hitTestContainerSlot(lay, mouse);
    for (int i = 0; i < Inventory::kSlotCount; ++i) {
        const Rectangle r = lay.slots[i];
        const InventorySlot& slot = st.slots()[static_cast<size_t>(i)];
        const bool filled = !slot.empty();
        const bool cont = slot.isContinuation();
        const int headIdx = filled ? st.resolveHeadSlot(i) : -1;
        const bool hov = filled && hoveredHead >= 0 && (headIdx == hoveredHead);

        DrawRectangleRec(r, hov ? kSlotHoverBg
                                : (cont ? Color{20, 29, 38, 224}
                                        : (filled ? kSlotFilledBg : kSlotBg)));
        DrawRectangleLinesEx(
            r, hov ? 1.8f : 1.0f,
            hov ? kTitleText
                : (filled ? (cont ? Fade(Inventory::itemDef(slot.id).accent, 0.45f)
                                  : Fade(Inventory::itemDef(slot.id).accent, 0.85f))
                          : kSlotBorder));

        DrawText(TextFormat("%02d", i + 1), static_cast<int>(r.x + 6.0f),
                 static_cast<int>(r.y + 5.0f), 10, kMutedText);

        if (cont) {
            const ItemDef& def = Inventory::itemDef(slot.id);
            DrawText(def.shortLabel, static_cast<int>(r.x + 26.0f),
                     static_cast<int>(r.y + 14.0f), 11, Fade(def.accent, 0.72f));
            DrawText(TextFormat("OCCUPIED (SLOT %02d)", headIdx + 1),
                     static_cast<int>(r.x + 8.0f), static_cast<int>(r.y + kSlotH - 15.0f),
                     9, Fade(kMutedText, 0.85f));
        } else if (filled) {
            const ItemDef& def = Inventory::itemDef(slot.id);
            drawContainerItemIcon(slot.id, r.x + 22.0f, r.y + 8.0f, 28.0f);
            const char* lbl = (slot.id == ItemId::ScrapMetal || slot.id == ItemId::Steel)
                                  ? TextFormat("%.2ft", slot.weightTons)
                                  : def.shortLabel;
            DrawText(lbl, static_cast<int>(r.x + r.width - 8.0f - MeasureText(lbl, 11)),
                     static_cast<int>(r.y + 11.0f), 11, def.accent);
            const char* wt = (slot.id == ItemId::ScrapMetal || slot.id == ItemId::Steel)
                                 ? def.shortLabel
                                 : TextFormat("%.1ft", slot.weightTons);
            DrawText(wt, static_cast<int>(r.x + r.width - 8.0f - MeasureText(wt, 10)),
                     static_cast<int>(r.y + 26.0f), 10, kMutedText);
            const char* tag =
                def.isMechPart
                    ? (def.slotCost > 1 ? TextFormat("%d SLOTS", def.slotCost) : "1 SLOT PART")
                    : (def.isWeapon ? "CLICK TO TAKE" : "STACK");
            DrawText(tag, static_cast<int>(r.x + 8.0f), static_cast<int>(r.y + kSlotH - 13.0f),
                     9, Fade(kBodyText, 0.72f));
        } else {
            const char* eTxt = "EMPTY";
            DrawText(eTxt,
                     static_cast<int>(r.x + (r.width - MeasureText(eTxt, 11)) * 0.5f),
                     static_cast<int>(r.y + (kSlotH - 11.0f) * 0.5f), 11, Fade(kMutedText, 0.45f));
        }
    }

    // Footer summary + transfer hint/status
    const float footerY = lay.panel.y + lay.panel.height - 40.0f;
    DrawLineEx(Vector2{lay.panel.x + kPad, footerY - 4.0f},
               Vector2{lay.panel.x + lay.panel.width - kPad, footerY - 4.0f}, 1.0f, kSlotBorder);
    DrawText(TextFormat("SLOTS %d/%d", st.usedSlotCount(), Inventory::kSlotCount),
             static_cast<int>(lay.panel.x + kPad), static_cast<int>(footerY + 2.0f),
             11, kMutedText);
    const char* rHint = "[CLICK] TRANSFER";
    DrawText(rHint, static_cast<int>(lay.panel.x + lay.panel.width - kPad - MeasureText(rHint, 11)),
             static_cast<int>(footerY + 2.0f), 11, kTitleText);
    if (!statusMsg_.empty()) {
        DrawText(statusMsg_.c_str(), static_cast<int>(lay.panel.x + kPad),
                 static_cast<int>(footerY + 19.0f), 10,
                 statusError_ ? kWeightFull : Color{130, 240, 195, 245});
    }
}

std::vector<SavedStorageContainer> BasementStorageSystem::captureState() const {
    std::vector<SavedStorageContainer> out;
    if (!enabled_) return out;
    out.reserve(kContainerCount);
    for (const ContainerUnit& u : containers_) {
        out.push_back(SavedStorageContainer{u.storage.slots()});
    }
    return out;
}

void BasementStorageSystem::applyState(const std::vector<SavedStorageContainer>& saved) {
    resetAll();
    const size_t n = std::min(saved.size(), static_cast<size_t>(kContainerCount));
    for (size_t i = 0; i < n; ++i) {
        Inventory& st = containers_[i].storage;
        st.clear();
        for (int s = 0; s < Inventory::kSlotCount; ++s) {
            const InventorySlot& sl = saved[i].slots[static_cast<size_t>(s)];
            st.setSlot(s, sl.id, sl.weightTons, sl.headSlot);
        }
    }
}
