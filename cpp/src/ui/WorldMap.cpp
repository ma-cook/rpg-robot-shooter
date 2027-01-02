#include "ui/WorldMap.hpp"

#include "core/MatchConfig.hpp"

#include <algorithm>
#include <cmath>

namespace {
// Palette harmonizing with the mech tactical HUD & Repair Bay overlays.
constexpr Color kBackdrop{6, 9, 14, 195};
constexpr Color kPanelBg{12, 17, 25, 245};
constexpr Color kPanelBorder{122, 224, 248, 200};
constexpr Color kHeaderBg{18, 25, 36, 245};
constexpr Color kTitleColor{146, 238, 255, 250};
constexpr Color kBodyText{226, 236, 244, 238};
constexpr Color kMutedText{152, 168, 188, 200};

// Map canvas layers (visible wherever explored within 200u).
constexpr Color kGroundSand{34, 32, 28, 255};
constexpr Color kGridLine{56, 66, 80, 75};
constexpr Color kRoadAsphalt{64, 72, 84, 255};
constexpr Color kRoadStripe{166, 158, 128, 155};
constexpr Color kHighwayDeck{86, 98, 114, 255};
constexpr Color kHighwayRail{138, 154, 174, 220};
constexpr Color kBuildingFill{106, 122, 142, 255};
constexpr Color kBuildingEdge{162, 184, 208, 235};
constexpr Color kLandmarkFill{136, 162, 194, 255};
constexpr Color kLandmarkEdge{188, 224, 255, 250};
constexpr Color kBasementFill{32, 54, 64, 130};
constexpr Color kBasementOutline{92, 194, 212, 175};

// Fog-of-war opaque cover (applied over unexplored areas outside 200u radius).
constexpr Color kFogColor{9, 12, 18, 255};

// Markers.
constexpr Color kRepairOkBg{22, 68, 56, 245};
constexpr Color kRepairOkAccent{74, 244, 178, 255};
constexpr Color kRepairDmgBg{72, 28, 22, 245};
constexpr Color kRepairDmgAccent{255, 112, 68, 255};
constexpr Color kPlayerArrow{255, 255, 255, 255};
constexpr Color kPlayerRing{118, 236, 255, 130};
constexpr Color kCompassBg{14, 20, 30, 235};
constexpr Color kCompassText{146, 238, 255, 245};

void drawRepairBayIcon(Vector2 center, float radius, bool damaged) {
    const Color bg = damaged ? kRepairDmgBg : kRepairOkBg;
    const Color accent = damaged ? kRepairDmgAccent : kRepairOkAccent;

    // Tactile diamond-shield badge.
    const Vector2 top{center.x, center.y - radius};
    const Vector2 right{center.x + radius, center.y};
    const Vector2 bot{center.x, center.y + radius};
    const Vector2 left{center.x - radius, center.y};
    DrawTriangle(top, left, right, bg);
    DrawTriangle(bot, right, left, bg);
    DrawLineEx(top, right, 1.8f, accent);
    DrawLineEx(right, bot, 1.8f, accent);
    DrawLineEx(bot, left, 1.8f, accent);
    DrawLineEx(left, top, 1.8f, accent);

    // Crisp repair cross / wrench emblem inside the badge.
    const float arm = radius * 0.44f;
    const float thick = std::max(2.0f, radius * 0.24f);
    DrawRectangleRec(Rectangle{center.x - arm, center.y - thick * 0.5f, arm * 2.0f, thick},
                     accent);
    DrawRectangleRec(Rectangle{center.x - thick * 0.5f, center.y - arm, thick, arm * 2.0f},
                     accent);
}
}  // namespace

WorldMap::~WorldMap() { unloadResources(); }

void WorldMap::unloadResources() {
    if (fogTextureLoaded_) {
        UnloadTexture(fogTexture_);
        fogTexture_ = Texture2D{};
        fogTextureLoaded_ = false;
    }
    if (staticBaseLoaded_) {
        UnloadRenderTexture(staticBaseTarget_);
        staticBaseTarget_ = RenderTexture2D{};
        staticBaseLoaded_ = false;
        staticBaseW_ = 0;
        staticBaseH_ = 0;
    }
}

void WorldMap::configure(const CityLayout& layout, const std::vector<Building>& buildings) {
    arenaSize_ = std::max(100.0f, layout.arenaSize);
    northExtension_ = std::max(0.0f, layout.northExtension);
    southExtension_ = std::max(0.0f, layout.southExtension);
    eastExtension_ = std::max(0.0f, layout.eastExtension);
    westExtension_ = std::max(0.0f, layout.westExtension);
    roads_ = layout.roads;
    craters_ = layout.craters;
    circularRoad_ = layout.circularRoad;
    centralTower_ = layout.centralTower;
    highway_ = layout.highway;
    railway_ = layout.railway;
    northFrontier_ = layout.northFrontier;
    basement_ = layout.basement;
    militaryBase_ = layout.militaryBase;
    baseFacilities_.clear();
    southMilitaryBase_ = layout.southMilitaryBase;
    southBaseFacilities_.clear();
    weaponsFactory_ = layout.weaponsFactory;
    factoryFacilities_.clear();

    buildings_.clear();
    buildings_.reserve(buildings.size());
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        const bool isLandmark = (i == 0 && b.floors >= 10);
        buildings_.push_back(MapBuilding{
            Vector2{b.boundsMin.x, b.boundsMin.z},
            Vector2{b.boundsMax.x, b.boundsMax.z},
            isLandmark,
        });
    }

    revealPoints_.clear();
    exploredMask_.assign(static_cast<size_t>(kFogGridSize) * static_cast<size_t>(kFogGridSize), 0);
    exploredCellCount_ = 0;
    fogDirty_ = true;
    staticBaseDirty_ = true;
    open_ = false;
}

void WorldMap::stampCircle(float worldX, float worldZ) {
    if (exploredMask_.empty()) return;

    const float half = arenaSize_ * 0.5f;
    const float xWestMax = half + westExtension_;
    const float totalX = arenaSize_ + eastExtension_ + westExtension_;
    const float totalZ = arenaSize_ + northExtension_ + southExtension_;
    const float zMax = half + northExtension_;
    const float invX = 1.0f / totalX;
    const float invZ = 1.0f / totalZ;
    const float cellWorld = std::max(totalX, totalZ) / static_cast<float>(kFogGridSize);
    // Feather 2 cells along the 200u circular rim for a clean antialiased border.
    const float feather = cellWorld * 1.8f;
    const float outerR = kRevealRadius + feather;

    // Map coordinates: u = (xWestMax - worldX) / totalX (-X is East/Right, +X is West/Left),
    //                  v = (zMax - worldZ) / totalZ (+Z is North/Up).
    const float centerU = (xWestMax - worldX) * invX;
    const float centerV = (zMax - worldZ) * invZ;
    const float radiusCellsX = outerR * invX * static_cast<float>(kFogGridSize);
    const float radiusCellsY = outerR * invZ * static_cast<float>(kFogGridSize);

    const int cx = static_cast<int>(std::floor(centerU * static_cast<float>(kFogGridSize)));
    const int cy = static_cast<int>(std::floor(centerV * static_cast<float>(kFogGridSize)));
    const int padX = static_cast<int>(std::ceil(radiusCellsX)) + 1;
    const int padY = static_cast<int>(std::ceil(radiusCellsY)) + 1;

    const int minX = std::max(0, cx - padX);
    const int maxX = std::min(kFogGridSize - 1, cx + padX);
    const int minY = std::max(0, cy - padY);
    const int maxY = std::min(kFogGridSize - 1, cy + padY);

    const float innerR = std::max(0.0f, kRevealRadius - feather * 0.5f);
    const float innerRSq = innerR * innerR;
    const float outerRSq = outerR * outerR;

    for (int py = minY; py <= maxY; ++py) {
        const float v = (static_cast<float>(py) + 0.5f) / static_cast<float>(kFogGridSize);
        const float wz = zMax - v * totalZ;
        const float dz = wz - worldZ;
        const float dzSq = dz * dz;
        const size_t rowOff = static_cast<size_t>(py) * static_cast<size_t>(kFogGridSize);

        for (int px = minX; px <= maxX; ++px) {
            uint8_t& cell = exploredMask_[rowOff + static_cast<size_t>(px)];
            if (cell == 255) continue;

            const float u = (static_cast<float>(px) + 0.5f) / static_cast<float>(kFogGridSize);
            const float wx = xWestMax - u * totalX;
            const float dx = wx - worldX;
            const float distSq = dx * dx + dzSq;
            if (distSq >= outerRSq) continue;

            uint8_t nextVal = 255;
            if (distSq > innerRSq) {
                const float dist = std::sqrt(distSq);
                const float t = std::clamp((outerR - dist) / std::max(1e-3f, outerR - innerR),
                                           0.0f, 1.0f);
                nextVal = static_cast<uint8_t>(std::round(t * 255.0f));
            }
            if (nextVal > cell) {
                const bool wasExplored = cell >= 128;
                const bool nowExplored = nextVal >= 128;
                cell = nextVal;
                if (!wasExplored && nowExplored) ++exploredCellCount_;
                fogDirty_ = true;
            }
        }
    }
}

void WorldMap::revealAround(const Vector3& worldPos) {
    const Vector2 p{worldPos.x, worldPos.z};
    if (!revealPoints_.empty()) {
        const float dx = p.x - revealPoints_.back().x;
        const float dy = p.y - revealPoints_.back().y;
        if (dx * dx + dy * dy < kStampSpacing * kStampSpacing) {
            return;
        }
        // Also skip recording redundant breadcrumbs if already very close to an earlier stamp.
        for (const Vector2& existing : revealPoints_) {
            const float ex = p.x - existing.x;
            const float ey = p.y - existing.y;
            if (ex * ex + ey * ey < (kStampSpacing * 0.75f) * (kStampSpacing * 0.75f)) {
                return;
            }
        }
    }
    revealPoints_.push_back(p);
    stampCircle(p.x, p.y);
}

void WorldMap::setMilitaryBase(const MilitaryBaseSystem* base) {
    baseFacilities_.clear();
    if (base != nullptr && base->enabled()) {
        militaryBase_ = base->spec();
        baseFacilities_ = base->facilityFootprints();
    }
    staticBaseDirty_ = true;
}

void WorldMap::setSouthMilitaryBase(const MilitaryBaseSystem* base) {
    southBaseFacilities_.clear();
    if (base != nullptr && base->enabled()) {
        southMilitaryBase_ = base->spec();
        southBaseFacilities_ = base->facilityFootprints();
    }
    staticBaseDirty_ = true;
}

void WorldMap::setWeaponsFactory(const WeaponsFactorySystem* factory) {
    factoryFacilities_.clear();
    if (factory != nullptr && factory->enabled()) {
        weaponsFactory_ = factory->spec();
        factoryFacilities_ = factory->facilityFootprints();
    }
    staticBaseDirty_ = true;
}

void WorldMap::restoreRevealPoints(const std::vector<Vector2>& points) {
    revealPoints_.clear();
    exploredMask_.assign(static_cast<size_t>(kFogGridSize) * static_cast<size_t>(kFogGridSize), 0);
    exploredCellCount_ = 0;
    fogDirty_ = true;

    revealPoints_.reserve(points.size());
    for (const Vector2& pt : points) {
        revealPoints_.push_back(pt);
        stampCircle(pt.x, pt.y);
    }
}

bool WorldMap::isExplored(float worldX, float worldZ) const {
    if (exploredMask_.empty()) return false;
    const float half = arenaSize_ * 0.5f;
    const float xWestMax = half + westExtension_;
    const float totalX = arenaSize_ + eastExtension_ + westExtension_;
    const float totalZ = arenaSize_ + northExtension_ + southExtension_;
    const float zMax = half + northExtension_;
    const float u = (xWestMax - worldX) / totalX;
    const float v = (zMax - worldZ) / totalZ;
    const int px = std::clamp(static_cast<int>(u * static_cast<float>(kFogGridSize)),
                              0, kFogGridSize - 1);
    const int py = std::clamp(static_cast<int>(v * static_cast<float>(kFogGridSize)),
                              0, kFogGridSize - 1);
    return exploredMask_[static_cast<size_t>(py) * static_cast<size_t>(kFogGridSize) +
                         static_cast<size_t>(px)] >= 128;
}

float WorldMap::exploredFraction() const {
    const int total = kFogGridSize * kFogGridSize;
    return total > 0 ? std::clamp(static_cast<float>(exploredCellCount_) /
                                      static_cast<float>(total),
                                  0.0f, 1.0f)
                     : 0.0f;
}

Vector2 WorldMap::worldToMapPixel(float worldX, float worldZ,
                                  const Rectangle& mapRect) const {
    const float half = arenaSize_ * 0.5f;
    const float xWestMax = half + westExtension_;
    const float totalX = arenaSize_ + eastExtension_ + westExtension_;
    const float totalZ = arenaSize_ + northExtension_ + southExtension_;
    const float zMax = half + northExtension_;
    const float u = (xWestMax - worldX) / totalX;
    const float v = (zMax - worldZ) / totalZ;
    return Vector2{
        mapRect.x + u * mapRect.width,
        mapRect.y + v * mapRect.height,
    };
}

void WorldMap::ensureFogTexture() const {
    if (fogTextureLoaded_) return;
    Image img = GenImageColor(kFogGridSize, kFogGridSize, kFogColor);
    fogTexture_ = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(fogTexture_, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(fogTexture_, TEXTURE_WRAP_CLAMP);
    fogTextureLoaded_ = true;
    fogDirty_ = true;
}

void WorldMap::uploadFogTextureIfDirty() const {
    if (!fogDirty_ || !fogTextureLoaded_) return;
    const size_t total = static_cast<size_t>(kFogGridSize) * static_cast<size_t>(kFogGridSize);
    fogPixelsScratch_.resize(total);
    for (size_t i = 0; i < total; ++i) {
        const uint8_t revealed = (i < exploredMask_.size()) ? exploredMask_[i] : 0;
        fogPixelsScratch_[i] = Color{
            kFogColor.r,
            kFogColor.g,
            kFogColor.b,
            static_cast<uint8_t>(255 - revealed),
        };
    }
    UpdateTexture(fogTexture_, fogPixelsScratch_.data());
    fogDirty_ = false;
}

void WorldMap::draw(const Vector3& playerPos, float playerYaw,
                    const RepairBaySystem& repairBays) const {
    if (!open_) return;

    ensureFogTexture();
    uploadFogTextureIfDirty();

    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());

    // Dim backdrop.
    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), kBackdrop);

    // Responsive centered square map inside a sleek tactical frame.
    constexpr float kHeaderH = 42.0f;
    constexpr float kLegendH = 44.0f;
    constexpr float kPad = 14.0f;
    const float maxMapSide = std::min(sw - 120.0f, sh - kHeaderH - kLegendH - kPad * 2.0f - 36.0f);
    const float mapSide = std::clamp(maxMapSide, 340.0f, 588.0f);
    const float panelW = mapSide + kPad * 2.0f;
    const float panelH = kHeaderH + mapSide + kLegendH + kPad * 2.0f;
    const float px = (sw - panelW) * 0.5f;
    const float py = (sh - panelH) * 0.5f;

    const Rectangle panel{px, py, panelW, panelH};
    DrawRectangleRec(panel, kPanelBg);
    DrawRectangleLinesEx(panel, 2.0f, kPanelBorder);

    // Header band.
    const Rectangle header{px + 1.0f, py + 1.0f, panelW - 2.0f, kHeaderH};
    DrawRectangleRec(header, kHeaderBg);
    DrawLineEx(Vector2{px, py + kHeaderH}, Vector2{px + panelW, py + kHeaderH},
               1.0f, Fade(kPanelBorder, 0.55f));

    DrawText("WORLD MAP", static_cast<int>(px + kPad),
             static_cast<int>(py + 11.0f), 20, kTitleColor);

    const char* expTxt = TextFormat("EXPLORED %d%%  |  %.0fu SCAN RADIUS",
                                    static_cast<int>(std::round(exploredFraction() * 100.0f)),
                                    kRevealRadius);
    const int expW = MeasureText(expTxt, 13);
    DrawText(expTxt, static_cast<int>(px + (panelW - static_cast<float>(expW)) * 0.5f + 12.0f),
             static_cast<int>(py + 15.0f), 13, kMutedText);

    const char* closeHint = "[M] CLOSE";
    const int closeW = MeasureText(closeHint, 12);
    DrawText(closeHint, static_cast<int>(px + panelW - kPad - static_cast<float>(closeW)),
             static_cast<int>(py + 15.0f), 12, kTitleColor);

    // Map canvas rectangle (preserves exact world aspect ratio with east, west, north & south extensions).
    const float totalX = arenaSize_ + eastExtension_ + westExtension_;
    const float totalZ = arenaSize_ + northExtension_ + southExtension_;
    const float scale = std::min(mapSide / totalX, mapSide / totalZ);
    const float mapW = totalX * scale;
    const float mapH = totalZ * scale;
    const Rectangle mapRect{px + (panelW - mapW) * 0.5f,
                            py + kHeaderH + kPad + (mapSide - mapH) * 0.5f,
                            mapW, mapH};

    // Bake static map layers (1..5c) ONCE into an offscreen RenderTexture2D
    // before entering scissor mode — eliminates ~1,200 2D draw calls every frame!
    const int baseTexW = std::max(64, static_cast<int>(std::lround(mapW)));
    const int baseTexH = std::max(64, static_cast<int>(std::lround(mapH)));
    ensureStaticBaseTexture(baseTexW, baseTexH, scale);

    BeginScissorMode(static_cast<int>(mapRect.x), static_cast<int>(mapRect.y),
                     static_cast<int>(mapRect.width), static_cast<int>(mapRect.height));

    if (staticBaseLoaded_ && staticBaseTarget_.id != 0) {
        DrawTexturePro(
            staticBaseTarget_.texture,
            Rectangle{0.0f, 0.0f, static_cast<float>(staticBaseW_),
                      -static_cast<float>(staticBaseH_)},
            mapRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
    } else {
        drawStaticLayers(mapRect, scale);
    }

    // 6. Fog-of-War overlay texture: hides every unexplored region outside
    //    the 200-unit radius of where the player has been!
    DrawTexturePro(
        fogTexture_,
        Rectangle{0.0f, 0.0f, static_cast<float>(kFogGridSize),
                  static_cast<float>(kFogGridSize)},
        mapRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);

    // 7. Explored Repair Bays (only shown once inside a player-visited 200u area).
    for (const RepairBaySystem::Bay& bay : repairBays.bays()) {
        if (!isExplored(bay.position.x, bay.position.z)) continue;
        const Vector2 bp = worldToMapPixel(bay.position.x, bay.position.z, mapRect);
        drawRepairBayIcon(bp, 8.5f, bay.damaged);
        const char* tag = bay.damaged ? "BAY [DMG]" : "REPAIR BAY";
        const int tw = MeasureText(tag, 10);
        const float tx = std::clamp(bp.x - static_cast<float>(tw) * 0.5f,
                                    mapRect.x + 4.0f, mapRect.x + mapRect.width - tw - 4.0f);
        const float ty = bp.y + 11.0f;
        DrawRectangle(static_cast<int>(tx - 3.0f), static_cast<int>(ty - 1.0f),
                      tw + 6, 12, Color{10, 14, 20, 210});
        DrawText(tag, static_cast<int>(tx), static_cast<int>(ty), 10,
                 bay.damaged ? kRepairDmgAccent : kRepairOkAccent);
    }

    // 7b. Mission Waypoints (bright yellow diamond beacons drawn ABOVE fog-of-war
    //     so the player can always locate marked objectives like the South Base Gate).
    if (!waypoints_.empty()) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTime()) * 5.2f);
        constexpr Color kWaypointDark{28, 22, 6, 235};
        for (const Waypoint& item : waypoints_) {
            const Vector2 wp = worldToMapPixel(item.position.x, item.position.z, mapRect);
            const Color wpCol = item.color;

            // Animated outer targeting pulse ring
            DrawCircleLines(static_cast<int>(wp.x), static_cast<int>(wp.y),
                            11.0f + pulse * 5.5f,
                            Fade(wpCol, 0.45f + 0.40f * (1.0f - pulse)));
            // Crisp rotated diamond marker
            const float r = 8.5f;
            const Vector2 top{wp.x, wp.y - r};
            const Vector2 right{wp.x + r, wp.y};
            const Vector2 bot{wp.x, wp.y + r};
            const Vector2 left{wp.x - r, wp.y};
            DrawTriangle(top, left, bot, wpCol);
            DrawTriangle(top, bot, right, wpCol);
            DrawLineEx(top, right, 1.5f, kWaypointDark);
            DrawLineEx(right, bot, 1.5f, kWaypointDark);
            DrawLineEx(bot, left, 1.5f, kWaypointDark);
            DrawLineEx(left, top, 1.5f, kWaypointDark);
            DrawCircleV(wp, 2.6f, kWaypointDark);

            const char* tag = item.label.empty() ? "WAYPOINT" : item.label.c_str();
            const int tw = MeasureText(tag, 11);
            const float tx = std::clamp(wp.x - static_cast<float>(tw) * 0.5f,
                                        mapRect.x + 4.0f,
                                        mapRect.x + mapRect.width - tw - 4.0f);
            const float ty = std::min(mapRect.y + mapRect.height - 16.0f, wp.y + 12.0f);
            DrawRectangle(static_cast<int>(tx - 4.0f), static_cast<int>(ty - 2.0f),
                          tw + 8, 14, Color{20, 18, 8, 225});
            DrawRectangleLinesEx(Rectangle{tx - 4.0f, ty - 2.0f,
                                           static_cast<float>(tw + 8), 14.0f},
                                 1.0f, Fade(wpCol, 0.85f));
            DrawText(tag, static_cast<int>(tx), static_cast<int>(ty), 11, wpCol);
        }
    }

    // 8. Live player position, 200-unit scan radius ring, and heading wedge.
    const Vector2 pp = worldToMapPixel(playerPos.x, playerPos.z, mapRect);
    const float revealPx = kRevealRadius * scale;
    DrawCircleLines(static_cast<int>(pp.x), static_cast<int>(pp.y), revealPx,
                    Fade(kPlayerRing, 0.55f));

    // Player forward (sin yaw, cos yaw) -> map vector (-sin yaw, -cos yaw).
    const Vector2 fwd{-std::sin(playerYaw), -std::cos(playerYaw)};
    const Vector2 right{-fwd.y, fwd.x};
    const Vector2 tip{pp.x + fwd.x * 9.5f, pp.y + fwd.y * 9.5f};
    const Vector2 backL{pp.x - fwd.x * 6.0f - right.x * 5.5f,
                        pp.y - fwd.y * 6.0f - right.y * 5.5f};
    const Vector2 backR{pp.x - fwd.x * 6.0f + right.x * 5.5f,
                        pp.y - fwd.y * 6.0f + right.y * 5.5f};
    DrawTriangle(tip, backL, backR, kPlayerArrow);
    DrawLineEx(tip, backL, 1.2f, kTitleColor);
    DrawLineEx(tip, backR, 1.2f, kTitleColor);

    EndScissorMode();

    // Crisp outer border around the map canvas.
    DrawRectangleLinesEx(mapRect, 1.5f, Fade(kPanelBorder, 0.85f));

    // Cardinal compass badges (N / S / E / W).
    auto drawCompassBadge = [&](const char* letter, float bx, float by) {
        DrawCircleV(Vector2{bx, by}, 10.5f, kCompassBg);
        DrawCircleLines(static_cast<int>(bx), static_cast<int>(by), 10.5f, kPanelBorder);
        const int lw = MeasureText(letter, 11);
        DrawText(letter, static_cast<int>(bx - static_cast<float>(lw) * 0.5f),
                 static_cast<int>(by - 5.5f), 11, kCompassText);
    };
    drawCompassBadge("N", mapRect.x + mapRect.width * 0.5f, mapRect.y + 14.0f);
    drawCompassBadge("S", mapRect.x + mapRect.width * 0.5f, mapRect.y + mapRect.height - 14.0f);
    drawCompassBadge("E", mapRect.x + mapRect.width - 14.0f, mapRect.y + mapRect.height * 0.5f);
    drawCompassBadge("W", mapRect.x + 14.0f, mapRect.y + mapRect.height * 0.5f);

    // Legend strip along the bottom.
    const float legY = mapRect.y + mapRect.height + 12.0f;
    float lx = px + kPad + 4.0f;
    auto drawSwatch = [&](Color fill, Color border, const char* label) {
        DrawRectangleRec(Rectangle{lx, legY + 3.0f, 12.0f, 12.0f}, fill);
        DrawRectangleLinesEx(Rectangle{lx, legY + 3.0f, 12.0f, 12.0f}, 1.0f, border);
        DrawText(label, static_cast<int>(lx + 17.0f), static_cast<int>(legY + 3.0f),
                 11, kBodyText);
        lx += 17.0f + static_cast<float>(MeasureText(label, 11)) + 16.0f;
    };

    drawSwatch(kRoadAsphalt, kRoadStripe, "ROADS");
    drawSwatch(kBuildingFill, kBuildingEdge, "BUILDINGS");

    // Operational Repair Bay icon legend.
    drawRepairBayIcon(Vector2{lx + 6.0f, legY + 9.0f}, 6.5f, false);
    DrawText("REPAIR BAY", static_cast<int>(lx + 17.0f), static_cast<int>(legY + 3.0f),
             11, kRepairOkAccent);
    lx += 17.0f + static_cast<float>(MeasureText("REPAIR BAY", 11)) + 16.0f;

    // Damaged Repair Bay icon legend.
    drawRepairBayIcon(Vector2{lx + 6.0f, legY + 9.0f}, 6.5f, true);
    DrawText("DAMAGED BAY", static_cast<int>(lx + 17.0f), static_cast<int>(legY + 3.0f),
             11, kRepairDmgAccent);
    lx += 17.0f + static_cast<float>(MeasureText("DAMAGED BAY", 11)) + 16.0f;

    // Player marker legend.
    DrawTriangle(Vector2{lx + 6.0f, legY + 3.0f}, Vector2{lx + 1.0f, legY + 14.0f},
                 Vector2{lx + 11.0f, legY + 14.0f}, kPlayerArrow);
    DrawText("YOU", static_cast<int>(lx + 16.0f), static_cast<int>(legY + 3.0f), 11, kTitleColor);
    lx += 16.0f + static_cast<float>(MeasureText("YOU", 11)) + 16.0f;

    if (!waypoints_.empty()) {
        const Color wpCol = waypoints_.front().color;
        const float wx = lx + 6.0f;
        const float wy = legY + 9.0f;
        DrawTriangle(Vector2{wx, wy - 6.0f}, Vector2{wx - 6.0f, wy}, Vector2{wx, wy + 6.0f},
                     wpCol);
        DrawTriangle(Vector2{wx, wy - 6.0f}, Vector2{wx, wy + 6.0f}, Vector2{wx + 6.0f, wy},
                     wpCol);
        DrawText("WAYPOINT", static_cast<int>(lx + 16.0f), static_cast<int>(legY + 3.0f),
                 11, wpCol);
    }
}

void WorldMap::ensureStaticBaseTexture(int texW, int texH, float scale) const {
    if (!staticBaseLoaded_ || staticBaseW_ != texW || staticBaseH_ != texH) {
        if (staticBaseLoaded_) {
            UnloadRenderTexture(staticBaseTarget_);
            staticBaseTarget_ = RenderTexture2D{};
            staticBaseLoaded_ = false;
        }
        staticBaseTarget_ = LoadRenderTexture(texW, texH);
        if (staticBaseTarget_.id != 0) {
            SetTextureFilter(staticBaseTarget_.texture, TEXTURE_FILTER_BILINEAR);
            staticBaseLoaded_ = true;
            staticBaseW_ = texW;
            staticBaseH_ = texH;
            staticBaseDirty_ = true;
        }
    }
    if (staticBaseLoaded_ && staticBaseDirty_) {
        BeginTextureMode(staticBaseTarget_);
        ClearBackground(kGroundSand);
        drawStaticLayers(Rectangle{0.0f, 0.0f, static_cast<float>(staticBaseW_),
                                   static_cast<float>(staticBaseH_)},
                         scale);
        EndTextureMode();
        staticBaseDirty_ = false;
    }
}

void WorldMap::drawStaticLayers(const Rectangle& mapRect, float scale) const {
    // 1. Wasteland base ground + 100-unit coordinate grid.
    DrawRectangleRec(mapRect, kGroundSand);
    const float half = arenaSize_ * 0.5f;
    const float xEastMin = -half - eastExtension_;
    const float xWestMax = half + westExtension_;
    const float zMin = -half - southExtension_;
    const float zMax = half + northExtension_;
    if (eastExtension_ > 1.0f) {
        const Vector2 wTL = worldToMapPixel(-half, half, mapRect);
        const Vector2 wBR = worldToMapPixel(xEastMin, -half, mapRect);
        DrawRectangleRec(Rectangle{wTL.x, wTL.y, wBR.x - wTL.x, wBR.y - wTL.y},
                         Color{28, 25, 22, 255});
    }
    if (westExtension_ > 1.0f) {
        const Vector2 wTL = worldToMapPixel(xWestMax, half, mapRect);
        const Vector2 wBR = worldToMapPixel(half, -half, mapRect);
        DrawRectangleRec(Rectangle{wTL.x, wTL.y, wBR.x - wTL.x, wBR.y - wTL.y},
                         Color{28, 25, 22, 255});
    }
    if (southExtension_ > 1.0f && !craters_.empty()) {
        // Dark scorched wasteland tint on the East & West cratered flanks of the South Robot Base.
        const float flankEdge = 178.0f;
        const Vector2 sEastTL = worldToMapPixel(-flankEdge, -half, mapRect);
        const Vector2 sEastBR = worldToMapPixel(xEastMin, zMin, mapRect);
        DrawRectangleRec(Rectangle{sEastTL.x, sEastTL.y, sEastBR.x - sEastTL.x, sEastBR.y - sEastTL.y},
                         Color{28, 25, 22, 255});
        const Vector2 sWestTL = worldToMapPixel(xWestMax, -half, mapRect);
        const Vector2 sWestBR = worldToMapPixel(flankEdge, zMin, mapRect);
        DrawRectangleRec(Rectangle{sWestTL.x, sWestTL.y, sWestBR.x - sWestTL.x, sWestBR.y - sWestTL.y},
                         Color{28, 25, 22, 255});
    }
    for (float coord = std::ceil(zMin / 100.0f) * 100.0f; coord < zMax; coord += 100.0f) {
        const Vector2 h0 = worldToMapPixel(xEastMin, coord, mapRect);
        const Vector2 h1 = worldToMapPixel(xWestMax, coord, mapRect);
        DrawLineEx(h0, h1, 1.0f, kGridLine);
    }
    for (float coord = std::ceil(xEastMin / 100.0f) * 100.0f; coord < xWestMax; coord += 100.0f) {
        const Vector2 v0 = worldToMapPixel(coord, zMin, mapRect);
        const Vector2 v1 = worldToMapPixel(coord, zMax, mapRect);
        DrawLineEx(v0, v1, 1.0f, kGridLine);
    }

    // 1a. East Wasteland impact craters (dark blasted basins + scorched rims).
    for (const CraterSpec& c : craters_) {
        const Vector2 cp = worldToMapPixel(c.position.x, c.position.z, mapRect);
        const float rPx = std::max(2.0f, c.radius * scale);
        DrawCircleV(cp, rPx * 1.12f, Color{58, 48, 38, 175});
        DrawCircleV(cp, rPx * 0.88f, Color{18, 16, 15, 225});
        DrawCircleLines(static_cast<int>(cp.x), static_cast<int>(cp.y),
                        rPx, Color{118, 96, 74, 170});
    }

    // 1b. Northern Frontier: Deep E-W Canyon chasm, Mountain Range, Bridge & Blocked Tunnel.
    if (northFrontier_.enabled) {
        // Deep canyon gorge band.
        const Vector2 cTL = worldToMapPixel(xWestMax, northFrontier_.northRimZ, mapRect);
        const Vector2 cBR = worldToMapPixel(xEastMin, northFrontier_.southRimZ, mapRect);
        DrawRectangleRec(Rectangle{cTL.x, cTL.y, cBR.x - cTL.x, cBR.y - cTL.y},
                         Color{16, 14, 14, 255});
        DrawLineEx(Vector2{cTL.x, cTL.y}, Vector2{cBR.x, cTL.y}, 1.5f, Color{148, 114, 78, 220});
        DrawLineEx(Vector2{cTL.x, cBR.y}, Vector2{cBR.x, cBR.y}, 1.5f, Color{148, 114, 78, 220});

        // Northern mountain range massif band.
        const Vector2 mTL = worldToMapPixel(xWestMax, northFrontier_.northLimitZ, mapRect);
        const Vector2 mBR = worldToMapPixel(xEastMin, northFrontier_.mountainStartZ, mapRect);
        DrawRectangleRec(Rectangle{mTL.x, mTL.y, mBR.x - mTL.x, mBR.y - mTL.y},
                         Color{58, 62, 68, 255});
        DrawLineEx(Vector2{mTL.x, mBR.y}, Vector2{mBR.x, mBR.y}, 1.6f, Color{138, 148, 162, 220});

        // Futuristic industrial canyon bridge spanning the gorge at x = 0.
        const Vector2 bTL = worldToMapPixel(northFrontier_.bridgeHalfWidth,
                                            northFrontier_.northRimZ + 4.0f, mapRect);
        const Vector2 bBR = worldToMapPixel(-northFrontier_.bridgeHalfWidth,
                                            northFrontier_.southRimZ - 4.0f, mapRect);
        const Rectangle brRect{bTL.x, bTL.y, std::max(4.0f, bBR.x - bTL.x), bBR.y - bTL.y};
        DrawRectangleRec(brRect, Color{78, 112, 134, 255});
        DrawRectangleLinesEx(brRect, 1.4f, Color{96, 228, 255, 240});

        // Blocked-off northern tunnel portal markers (central highway + NW/NE raised highways).
        const Vector2 tp = worldToMapPixel(0.0f, northFrontier_.tunnelPortalZ, mapRect);
        DrawRectangle(static_cast<int>(tp.x - 7.0f), static_cast<int>(tp.y - 4.0f),
                      14, 8, Color{220, 62, 48, 255});
        for (const auto& ht : northFrontier_.highwayTunnels) {
            const Vector2 htp = worldToMapPixel(ht.portalPos.x, ht.portalPos.z, mapRect);
            DrawRectanglePro(Rectangle{htp.x, htp.y, 13.0f, 7.0f},
                             Vector2{6.5f, 3.5f}, -ht.yaw * RAD2DEG,
                             Color{220, 62, 48, 255});
        }
    }

    // 2. Central underground basement footprint (+ South ramp & side rooms).
    if (basement_.enabled) {
        const Vector2 bTL = worldToMapPixel(basement_.center.x + basement_.halfX,
                                            basement_.center.z + basement_.halfZ, mapRect);
        const Vector2 bBR = worldToMapPixel(basement_.center.x - basement_.halfX,
                                            basement_.center.z - basement_.halfZ, mapRect);
        const Rectangle bRect{bTL.x, bTL.y, bBR.x - bTL.x, bBR.y - bTL.y};
        DrawRectangleRec(bRect, kBasementFill);
        DrawRectangleLinesEx(bRect, 1.2f, kBasementOutline);
        // South ramp corridor leading from street mouth to the flush South basement doors.
        const Vector2 rTL = worldToMapPixel(basement_.rampX + basement_.rampHalfWidth,
                                            basement_.rampBottomZ, mapRect);
        const Vector2 rBR = worldToMapPixel(basement_.rampX - basement_.rampHalfWidth,
                                            basement_.rampTopZ, mapRect);
        const Rectangle rRect{rTL.x, rTL.y, std::max(3.0f, rBR.x - rTL.x),
                              std::max(3.0f, rBR.y - rTL.y)};
        DrawRectangleRec(rRect, kBasementFill);
        DrawRectangleLinesEx(rRect, 1.1f, kBasementOutline);
        if (basement_.hasSideRoom) {
            const Vector2 sTL = worldToMapPixel(basement_.sideRoomMaxX, basement_.sideRoomMaxZ, mapRect);
            const Vector2 sBR = worldToMapPixel(basement_.sideRoomMinX, basement_.sideRoomMinZ, mapRect);
            const Rectangle sRect{sTL.x, sTL.y, sBR.x - sTL.x, sBR.y - sTL.y};
            DrawRectangleRec(sRect, kBasementFill);
            DrawRectangleLinesEx(sRect, 1.2f, kBasementOutline);
            if (basement_.hasSmallRobotFactory) {
                const Vector2 fp = worldToMapPixel(basement_.factorySpawnPos.x,
                                                   basement_.factorySpawnPos.z, mapRect);
                DrawCircle(static_cast<int>(fp.x), static_cast<int>(fp.y), 4.5f,
                           Color{56, 224, 255, 255});
                DrawCircleLines(static_cast<int>(fp.x), static_cast<int>(fp.y), 7.0f,
                                Color{220, 248, 255, 230});
            }
        }
        if (basement_.hasAllySideRoom) {
            const Vector2 aTL = worldToMapPixel(basement_.allyRoomMaxX, basement_.allyRoomMaxZ, mapRect);
            const Vector2 aBR = worldToMapPixel(basement_.allyRoomMinX, basement_.allyRoomMinZ, mapRect);
            const Rectangle aRect{aTL.x, aTL.y, aBR.x - aTL.x, aBR.y - aTL.y};
            DrawRectangleRec(aRect, kBasementFill);
            DrawRectangleLinesEx(aRect, 1.2f, kBasementOutline);
            const Vector2 afp = worldToMapPixel(basement_.allyFactoryPos.x,
                                                basement_.allyFactoryPos.z, mapRect);
            DrawCircle(static_cast<int>(afp.x), static_cast<int>(afp.y), 4.5f,
                       Color{88, 242, 162, 255});
            DrawCircleLines(static_cast<int>(afp.x), static_cast<int>(afp.y), 7.0f,
                            Color{210, 255, 232, 230});
        }
        if (basement_.hasStorageSideRoom) {
            const Vector2 stTL = worldToMapPixel(basement_.storageRoomMaxX, basement_.storageRoomMaxZ, mapRect);
            const Vector2 stBR = worldToMapPixel(basement_.storageRoomMinX, basement_.storageRoomMinZ, mapRect);
            const Rectangle stRect{stTL.x, stTL.y, stBR.x - stTL.x, stBR.y - stTL.y};
            DrawRectangleRec(stRect, kBasementFill);
            DrawRectangleLinesEx(stRect, 1.2f, kBasementOutline);
            const Vector2 stMid = worldToMapPixel(
                (basement_.storageRoomMinX + basement_.storageRoomMaxX) * 0.5f,
                basement_.storageDoorCenterZ, mapRect);
            DrawRectangle(static_cast<int>(stMid.x - 4.0f), static_cast<int>(stMid.y - 4.0f),
                          8, 8, Color{242, 178, 68, 245});
        }
        if (basement_.hasCommandSideRoom) {
            const Vector2 cTL = worldToMapPixel(basement_.commandRoomMaxX, basement_.commandRoomMaxZ, mapRect);
            const Vector2 cBR = worldToMapPixel(basement_.commandRoomMinX, basement_.commandRoomMinZ, mapRect);
            const Rectangle cRect{cTL.x, cTL.y, cBR.x - cTL.x, cBR.y - cTL.y};
            DrawRectangleRec(cRect, kBasementFill);
            DrawRectangleLinesEx(cRect, 1.2f, kBasementOutline);
            const Vector2 cMid = worldToMapPixel(basement_.commandConsolePos.x,
                                                 basement_.commandConsolePos.z, mapRect);
            DrawRectangle(static_cast<int>(cMid.x - 4.0f), static_cast<int>(cMid.y - 4.0f),
                          8, 8, Color{64, 224, 255, 245});
        }
        if (basement_.hasMediumFactorySideRoom) {
            const Vector2 mTL = worldToMapPixel(basement_.mediumRoomMaxX, basement_.mediumRoomMaxZ, mapRect);
            const Vector2 mBR = worldToMapPixel(basement_.mediumRoomMinX, basement_.mediumRoomMinZ, mapRect);
            const Rectangle mRect{mTL.x, mTL.y, mBR.x - mTL.x, mBR.y - mTL.y};
            DrawRectangleRec(mRect, kBasementFill);
            DrawRectangleLinesEx(mRect, 1.2f, kBasementOutline);
            const Vector2 mfp = worldToMapPixel(basement_.mediumFactoryPos.x,
                                                basement_.mediumFactoryPos.z, mapRect);
            DrawCircle(static_cast<int>(mfp.x), static_cast<int>(mfp.y), 5.0f,
                       Color{72, 232, 152, 240});
            DrawCircleLines(static_cast<int>(mfp.x), static_cast<int>(mfp.y), 8.0f,
                            Color{242, 186, 76, 230});
        }
    }

    // 3. Roads (asphalt ribbons + subtle center line + circular central ring road).
    for (const CityRoad& road : roads_) {
        const Vector2 c = worldToMapPixel(road.center.x, road.center.z, mapRect);
        const float w = std::max(2.0f, road.half.x * 2.0f * scale);
        const float h = std::max(2.0f, road.half.z * 2.0f * scale);
        const float rotDeg = -road.yaw * RAD2DEG;
        DrawRectanglePro(Rectangle{c.x, c.y, w, h}, Vector2{w * 0.5f, h * 0.5f},
                         rotDeg, kRoadAsphalt);
        // Thin centerline stripe along the road's longer axis.
        if (w >= h) {
            DrawRectanglePro(Rectangle{c.x, c.y, w * 0.96f, std::max(1.0f, h * 0.14f)},
                             Vector2{w * 0.48f, std::max(0.5f, h * 0.07f)},
                             rotDeg, kRoadStripe);
        } else {
            DrawRectanglePro(Rectangle{c.x, c.y, std::max(1.0f, w * 0.14f), h * 0.96f},
                             Vector2{std::max(0.5f, w * 0.07f), h * 0.48f},
                             rotDeg, kRoadStripe);
        }
    }
    if (circularRoad_.enabled && circularRoad_.radius > 5.0f) {
        const Vector2 cc = worldToMapPixel(circularRoad_.center.x, circularRoad_.center.z, mapRect);
        const float rIn = std::max(1.0f, (circularRoad_.radius - circularRoad_.halfWidth) * scale);
        const float rOut = std::max(rIn + 2.0f, (circularRoad_.radius + circularRoad_.halfWidth) * scale);
        DrawRing(cc, rIn, rOut, 0.0f, 360.0f, 48, kRoadAsphalt);
        DrawCircleLines(static_cast<int>(cc.x), static_cast<int>(cc.y),
                        circularRoad_.radius * scale, kRoadStripe);
        if (circularRoad_.halfWidth >= 9.0f) {
            DrawCircleLines(static_cast<int>(cc.x), static_cast<int>(cc.y),
                            (circularRoad_.radius - circularRoad_.halfWidth * 0.5f) * scale,
                            Fade(kRoadStripe, 0.55f));
            DrawCircleLines(static_cast<int>(cc.x), static_cast<int>(cc.y),
                            (circularRoad_.radius + circularRoad_.halfWidth * 0.5f) * scale,
                            Fade(kRoadStripe, 0.55f));
        }
    }

    // 4. Raised oval highway loop (segment lines).
    if (highway_.segmentCount >= 8) {
        const int segs = highway_.segmentCount;
        const float deckPx = std::max(2.5f, highway_.deckWidth * scale);
        for (int i = 0; i < segs; ++i) {
            const float a0 = (static_cast<float>(i) / static_cast<float>(segs)) * 2.0f * PI;
            const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * 2.0f * PI;
            const Vector2 p0 = worldToMapPixel(
                highway_.center.x + std::cos(a0) * highway_.radiusX,
                highway_.center.z + std::sin(a0) * highway_.radiusZ, mapRect);
            const Vector2 p1 = worldToMapPixel(
                highway_.center.x + std::cos(a1) * highway_.radiusX,
                highway_.center.z + std::sin(a1) * highway_.radiusZ, mapRect);
            DrawLineEx(p0, p1, deckPx + 1.4f, kHighwayRail);
            DrawLineEx(p0, p1, deckPx, kHighwayDeck);
        }
        // East-West highway cross-branch intersecting the Central Tower.
        if (highway_.hasCentralCrossBranch) {
            const Vector2 hE = worldToMapPixel(highway_.center.x - highway_.radiusX,
                                               highway_.center.z, mapRect);
            const Vector2 hW = worldToMapPixel(highway_.center.x + highway_.radiusX,
                                               highway_.center.z, mapRect);
            const float bPx = std::max(2.2f, highway_.crossBranchWidth * scale);
            DrawLineEx(hE, hW, bPx + 1.4f, kHighwayRail);
            DrawLineEx(hE, hW, bPx, kHighwayDeck);
        }
        // Outward diagonal corner highway extensions (NW, NE, SE, SW):
        //   - NW & NE cross the North Canyon on half-destroyed bridges (2 visible missing
        //     span breaks) and terminate at blocked-off mountain tunnels!
        //   - SE & SW terminate in collapsed map-edge highway drops.
        for (const HighwaySpurSpec& spur : highway_.spurs) {
            const float dx = spur.end.x - spur.start.x;
            const float dz = spur.end.z - spur.start.z;
            const float len = std::hypot(dx, dz);
            if (len < 10.0f) continue;
            const float sPx = std::max(2.2f, spur.width * scale);
            if (spur.crossesNorthCanyon && dz > 10.0f) {
                const float uz = dz / len;
                const float dSouth = (spur.canyonSouthRimZ - spur.start.z) / uz;
                const float dNorth = (spur.canyonNorthRimZ - spur.start.z) / uz;
                const float cSpan = std::max(1.0f, dNorth - dSouth);
                const float segs[3][2] = {
                    {0.0f, (dSouth + cSpan * 0.22f) / len},
                    {(dSouth + cSpan * 0.43f) / len, (dSouth + cSpan * 0.65f) / len},
                    {(dSouth + cSpan * 0.85f) / len, 1.0f},
                };
                for (int si = 0; si < 3; ++si) {
                    const float t0 = std::clamp(segs[si][0], 0.0f, 1.0f);
                    const float t1 = std::clamp(segs[si][1], 0.0f, 1.0f);
                    if (t1 <= t0 + 0.005f) continue;
                    const Vector2 pa = worldToMapPixel(spur.start.x + dx * t0,
                                                       spur.start.z + dz * t0, mapRect);
                    const Vector2 pb = worldToMapPixel(spur.start.x + dx * t1,
                                                       spur.start.z + dz * t1, mapRect);
                    DrawLineEx(pa, pb, sPx + 1.4f, kHighwayRail);
                    DrawLineEx(pa, pb, sPx, si == 1 ? Color{112, 138, 156, 240} : kHighwayDeck);
                }
            } else {
                const float intactFrac = std::clamp(1.0f - spur.collapsedEndLength / len, 0.2f, 0.98f);
                const float midX = spur.start.x + dx * intactFrac;
                const float midZ = spur.start.z + dz * intactFrac;
                const Vector2 pStart = worldToMapPixel(spur.start.x, spur.start.z, mapRect);
                const Vector2 pBreak = worldToMapPixel(midX, midZ, mapRect);
                const Vector2 pEnd = worldToMapPixel(spur.end.x, spur.end.z, mapRect);
                DrawLineEx(pStart, pBreak, sPx + 1.4f, kHighwayRail);
                DrawLineEx(pStart, pBreak, sPx, kHighwayDeck);
                // Dashed / darkened collapsed highway section at the map edge.
                const Vector2 pMidColl = Vector2Lerp(pBreak, pEnd, 0.45f);
                DrawLineEx(pBreak, pMidColl, sPx * 0.85f, Color{112, 92, 78, 220});
                DrawLineEx(Vector2Lerp(pBreak, pEnd, 0.62f), pEnd, sPx * 0.72f,
                           Color{96, 78, 68, 195});
            }
        }
        // Curved highway on/off ramps.
        for (const HighwayRampSpec& ramp : highway_.ramps) {
            const float rampPx = std::max(2.0f, ramp.width * scale);
            HighwayRampPoint prev = sampleHighwayRamp(highway_, ramp, 0.0f);
            for (int k = 1; k <= 10; ++k) {
                const HighwayRampPoint next =
                    sampleHighwayRamp(highway_, ramp, static_cast<float>(k) / 10.0f);
                DrawLineEx(worldToMapPixel(prev.x, prev.z, mapRect),
                           worldToMapPixel(next.x, next.z, mapRect),
                           rampPx, kHighwayDeck);
                prev = next;
            }
        }
    }

    // 4b. South East-to-West raised double-track railway line.
    if (railway_.enabled) {
        const Vector2 r0 = worldToMapPixel(railway_.xMin, railway_.z, mapRect);
        const Vector2 r1 = worldToMapPixel(railway_.xMax, railway_.z, mapRect);
        const float railW = std::max(3.0f, railway_.width * scale);
        DrawLineEx(r0, r1, railW + 1.5f, Color{192, 166, 98, 225});
        DrawLineEx(r0, r1, railW * 0.65f, Color{58, 72, 90, 255});
    }

    // 5. Buildings (crisp architectural footprints, landmark tower accented).
    for (const MapBuilding& b : buildings_) {
        // World +X maps left and +Z maps up, so (maxX, maxZ) is top-left in pixel space.
        const Vector2 tl = worldToMapPixel(b.maxXZ.x, b.maxXZ.y, mapRect);
        const Vector2 br = worldToMapPixel(b.minXZ.x, b.minXZ.y, mapRect);
        const Rectangle rect{
            tl.x,
            tl.y,
            std::max(2.0f, br.x - tl.x),
            std::max(2.0f, br.y - tl.y),
        };
        DrawRectangleRec(rect, b.landmark ? kLandmarkFill : kBuildingFill);
        DrawRectangleLinesEx(rect, b.landmark ? 1.5f : 1.0f,
                             b.landmark ? kLandmarkEdge : kBuildingEdge);
    }
    if (centralTower_.enabled) {
        const Vector2 tl = worldToMapPixel(
            centralTower_.center.x + centralTower_.halfX,
            centralTower_.center.z + centralTower_.halfZ, mapRect);
        const Vector2 br = worldToMapPixel(
            centralTower_.center.x - centralTower_.halfX,
            centralTower_.center.z - centralTower_.halfZ, mapRect);
        const Rectangle cRect{tl.x, tl.y, std::max(4.0f, br.x - tl.x),
                              std::max(4.0f, br.y - tl.y)};
        DrawRectangleRec(cRect, kLandmarkFill);
        DrawRectangleLinesEx(cRect, 1.8f, kLandmarkEdge);
    }

    // 5b. Fortified North AI Military Base perimeter & internal facilities.
    if (militaryBase_.enabled) {
        const Vector2 tl = worldToMapPixel(
            militaryBase_.center.x + militaryBase_.halfX,
            militaryBase_.center.z + militaryBase_.halfZ, mapRect);
        const Vector2 br = worldToMapPixel(
            militaryBase_.center.x - militaryBase_.halfX,
            militaryBase_.center.z - militaryBase_.halfZ, mapRect);
        const Rectangle baseRect{tl.x, tl.y, std::max(4.0f, br.x - tl.x),
                                 std::max(4.0f, br.y - tl.y)};
        DrawRectangleRec(baseRect, Color{48, 28, 30, 175});
        DrawRectangleLinesEx(baseRect, 2.2f, Color{235, 76, 66, 235});

        for (const auto& f : baseFacilities_) {
            const Vector2 ftl = worldToMapPixel(f.maxXZ.x, f.maxXZ.y, mapRect);
            const Vector2 fbr = worldToMapPixel(f.minXZ.x, f.minXZ.y, mapRect);
            const Rectangle fr{ftl.x, ftl.y, std::max(3.0f, fbr.x - ftl.x),
                               std::max(3.0f, fbr.y - ftl.y)};
            DrawRectangleRec(fr, Fade(f.color, 0.72f));
            DrawRectangleLinesEx(fr, 1.2f, f.color);
        }
    }

    // 5b2. South Robot Base (half-destroyed ruin in New Game, functional in Skirmish).
    if (southMilitaryBase_.enabled) {
        const Vector2 tl = worldToMapPixel(
            southMilitaryBase_.center.x + southMilitaryBase_.halfX,
            southMilitaryBase_.center.z + southMilitaryBase_.halfZ, mapRect);
        const Vector2 br = worldToMapPixel(
            southMilitaryBase_.center.x - southMilitaryBase_.halfX,
            southMilitaryBase_.center.z - southMilitaryBase_.halfZ, mapRect);
        const Rectangle baseRect{tl.x, tl.y, std::max(4.0f, br.x - tl.x),
                                 std::max(4.0f, br.y - tl.y)};
        const bool isRuined = southMilitaryBase_.ruined;
        const bool isAllied = !isRuined && southMilitaryBase_.teamId == kPlayerTeam;
        const Color fillCol = isRuined
                                  ? Color{44, 40, 36, 175}
                                  : (isAllied ? Color{24, 42, 64, 180}
                                              : Color{48, 28, 30, 175});
        const Color edgeCol = isRuined
                                  ? Color{150, 134, 114, 215}
                                  : (isAllied ? Color{76, 192, 255, 240}
                                              : Color{235, 76, 66, 235});
        DrawRectangleRec(baseRect, fillCol);
        DrawRectangleLinesEx(baseRect, 2.2f, edgeCol);

        for (const auto& f : southBaseFacilities_) {
            const Vector2 ftl = worldToMapPixel(f.maxXZ.x, f.maxXZ.y, mapRect);
            const Vector2 fbr = worldToMapPixel(f.minXZ.x, f.minXZ.y, mapRect);
            const Rectangle fr{ftl.x, ftl.y, std::max(3.0f, fbr.x - ftl.x),
                               std::max(3.0f, fbr.y - ftl.y)};
            const Color fCol = isRuined ? Color{112, 106, 98, 200} : f.color;
            DrawRectangleRec(fr, Fade(fCol, 0.72f));
            DrawRectangleLinesEx(fr, 1.2f, fCol);
        }
    }

    // 5c. Run-down East Weapons Factory compound & 3 production halls.
    if (weaponsFactory_.enabled) {
        const Vector2 tl = worldToMapPixel(
            weaponsFactory_.center.x + weaponsFactory_.halfX,
            weaponsFactory_.center.z + weaponsFactory_.halfZ, mapRect);
        const Vector2 br = worldToMapPixel(
            weaponsFactory_.center.x - weaponsFactory_.halfX,
            weaponsFactory_.center.z - weaponsFactory_.halfZ, mapRect);
        const Rectangle facRect{tl.x, tl.y, std::max(4.0f, br.x - tl.x),
                                std::max(4.0f, br.y - tl.y)};
        DrawRectangleRec(facRect, Color{48, 38, 26, 170});
        DrawRectangleLinesEx(facRect, 2.0f, Color{224, 152, 68, 225});

        for (const auto& f : factoryFacilities_) {
            const Vector2 ftl = worldToMapPixel(f.maxXZ.x, f.maxXZ.y, mapRect);
            const Vector2 fbr = worldToMapPixel(f.minXZ.x, f.minXZ.y, mapRect);
            const Rectangle fr{ftl.x, ftl.y, std::max(3.0f, fbr.x - ftl.x),
                               std::max(3.0f, fbr.y - ftl.y)};
            DrawRectangleRec(fr, Fade(f.tint, 0.72f));
            DrawRectangleLinesEx(fr, 1.2f, f.tint);
        }
    }
}
