/**
 * WorldMap — full-world 2D tactical map overlay toggled with the [M] key.
 *
 * Features:
 *   - Displays the entire arena (600x600 in Duel, 1200x1200 in Survival) with
 *     North (+Z) at top and East (-X) at right (matching the FPS view & minimap).
 *   - 200-unit circular fog-of-war exploration: only areas within 200 units of
 *     anywhere the player has traveled are revealed; unexplored regions remain
 *     obscured under dark fog.
 *   - Marks Roads (and the raised oval highway), Buildings (with the central
 *     10-story landmark highlighted), Central Basement outline, Repair Bays
 *     (color-coded operational vs damaged, hidden until explored), and the
 *     player's live position, heading arrow, and 200u scan radius.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common.hpp"
#include "rpg/RepairBaySystem.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/MilitaryBaseSystem.hpp"
#include "world/WeaponsFactorySystem.hpp"

class WorldMap {
public:
    static constexpr float kRevealRadius = 200.0f;
    static constexpr int kFogGridSize = 256;
    /** Minimum player travel (world units) before recording a new reveal stamp. */
    static constexpr float kStampSpacing = 6.0f;

    WorldMap() = default;
    ~WorldMap();

    WorldMap(const WorldMap&) = delete;
    WorldMap& operator=(const WorldMap&) = delete;

    /** Populate static map geometry (roads, highway, buildings, basement). */
    void configure(const CityLayout& layout, const std::vector<Building>& buildings);

    /** Supply North Military Base facility footprints for the map overlay. */
    void setMilitaryBase(const MilitaryBaseSystem* base);
    /** Supply South Robot Base facility footprints for the map overlay. */
    void setSouthMilitaryBase(const MilitaryBaseSystem* base);
    /** Supply East Weapons Factory compound footprints for the map overlay. */
    void setWeaponsFactory(const WeaponsFactorySystem* factory);

    /** Reveal the 200-unit circular neighborhood around `worldPos`. */
    void revealAround(const Vector3& worldPos);

    /** Query whether world XZ coordinate has been explored within 200u. */
    [[nodiscard]] bool isExplored(float worldX, float worldZ) const;

    /** Fraction of the entire world map currently revealed (0..1). */
    [[nodiscard]] float exploredFraction() const;

    /** Toggle / query open state (`M` key). */
    void toggleOpen() { open_ = !open_; }
    void setOpen(bool open) { open_ = open; }
    [[nodiscard]] bool isOpen() const { return open_; }

    /** Draw the full-world 2D map overlay when open. */
    void draw(const Vector3& playerPos, float playerYaw,
              const RepairBaySystem& repairBays) const;

    /** Prewarm the 256x256 fog-of-war GPU texture during match loading. */
    void prewarmResources() const {
        ensureFogTexture();
        uploadFogTextureIfDirty();
    }
    [[nodiscard]] bool fogTextureReady() const { return fogTextureLoaded_; }

    /** Save/load accessors for explored fog-of-war centers (world XZ). */
    [[nodiscard]] const std::vector<Vector2>& revealPoints() const {
        return revealPoints_;
    }
    void restoreRevealPoints(const std::vector<Vector2>& points);

    /** One persistent map waypoint (shown on World Map above fog, Minimap, and HUD Compass). */
    struct Waypoint {
        Vector3 position{};
        std::string label = "WAYPOINT";
        Color color{255, 224, 48, 255};
    };

    /** Set a single persistent mission waypoint (replaces existing waypoints). */
    void setWaypoint(const Vector3& worldPos, const char* label = "WAYPOINT",
                     Color color = Color{255, 224, 48, 255}) {
        waypoints_.clear();
        addWaypoint(worldPos, label, color);
    }
    /** Add an additional persistent waypoint (shown on World Map, Minimap, and HUD Compass). */
    void addWaypoint(const Vector3& worldPos, const char* label = "WAYPOINT",
                     Color color = Color{255, 224, 48, 255}) {
        Waypoint wp{};
        wp.position = worldPos;
        wp.label = (label != nullptr && label[0] != '\0') ? label : "WAYPOINT";
        wp.color = color;
        waypoints_.push_back(std::move(wp));
    }
    void clearWaypoint() { waypoints_.clear(); }
    void removeWaypointByLabel(const char* label) {
        if (label == nullptr) return;
        waypoints_.erase(
            std::remove_if(waypoints_.begin(), waypoints_.end(),
                           [&](const Waypoint& wp) { return wp.label == label; }),
            waypoints_.end());
    }
    void clearWaypoints() { waypoints_.clear(); }
    [[nodiscard]] bool hasWaypoint() const { return !waypoints_.empty(); }
    [[nodiscard]] Vector3 waypointPosition() const {
        return waypoints_.empty() ? Vector3{} : waypoints_.front().position;
    }
    [[nodiscard]] const std::vector<Waypoint>& waypoints() const { return waypoints_; }

    /** Map world (x, z) -> screen pixel inside `mapRect` (North = up, -X = right). */
    [[nodiscard]] Vector2 worldToMapPixel(float worldX, float worldZ,
                                          const Rectangle& mapRect) const;

private:
    struct MapBuilding {
        Vector2 minXZ{};
        Vector2 maxXZ{};
        bool landmark = false;
    };

    void stampCircle(float worldX, float worldZ);
    void ensureFogTexture() const;
    void uploadFogTextureIfDirty() const;
    void ensureStaticBaseTexture(int texW, int texH, float scale) const;
    void drawStaticLayers(const Rectangle& mapRect, float scale) const;
    void unloadResources();

    float arenaSize_ = CityLayout::kDefaultArenaSize;
    float northExtension_ = 0.0f;
    float southExtension_ = 0.0f;
    float eastExtension_ = 0.0f;
    float westExtension_ = 0.0f;
    std::vector<CityRoad> roads_;
    std::vector<CraterSpec> craters_;
    CircularRoadSpec circularRoad_{};
    CentralTowerSpec centralTower_{};
    HighwaySpec highway_{};
    RaisedRailwaySpec railway_{};
    NorthFrontierSpec northFrontier_{};
    BasementSpec basement_{};
    MilitaryBaseSpec militaryBase_{};
    std::vector<MilitaryBaseSystem::FacilityFootprint> baseFacilities_;
    MilitaryBaseSpec southMilitaryBase_{};
    std::vector<MilitaryBaseSystem::FacilityFootprint> southBaseFacilities_;
    WeaponsFactorySpec weaponsFactory_{};
    std::vector<WeaponsFactorySystem::FacilityFootprint> factoryFacilities_;
    std::vector<MapBuilding> buildings_;

    // Mission/map waypoints (drawn above fog-of-war so objectives are always visible).
    std::vector<Waypoint> waypoints_;

    // Exploration state: deduplicated visited points + 256x256 smooth alpha mask.
    std::vector<Vector2> revealPoints_;
    std::vector<uint8_t> exploredMask_;  // 0 = unexplored fog, 255 = revealed
    int exploredCellCount_ = 0;
    mutable bool fogDirty_ = true;

    mutable Texture2D fogTexture_{};
    mutable bool fogTextureLoaded_ = false;
    mutable std::vector<Color> fogPixelsScratch_;

    // Cached static map layers (ground, craters, roads, highway, railway, buildings, bases)
    // baked ONCE into an offscreen RenderTexture2D so WorldMap::draw costs 1 texture blit/frame!
    mutable RenderTexture2D staticBaseTarget_{};
    mutable bool staticBaseLoaded_ = false;
    mutable bool staticBaseDirty_ = true;
    mutable int staticBaseW_ = 0;
    mutable int staticBaseH_ = 0;

    bool open_ = false;
};
