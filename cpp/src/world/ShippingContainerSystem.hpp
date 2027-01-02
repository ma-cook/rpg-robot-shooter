/**
 * ShippingContainerSystem — Open industrial shipping containers scattered
 * across empty areas of the city map and East Weapons Factory yard, plus
 * 3 unopened interactive lootable shipping containers placed inside the
 * Handgun Plant, Rifle Arsenal, and Rocket Foundry.
 *
 * Each unopened factory container holds:
 *   - 1.0 ton of Steel (counts 2x toward scrap metal repair costs)
 *   - 1 upgraded Mk-II weapon matching its factory:
 *       * Handgun Plant  -> Mk-II Pulse Pistol
 *       * Rifle Arsenal  -> Mk-II Rail Rifle
 *       * Rocket Foundry -> Mk-II Siege Rocket Pod
 */

#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "rpg/Inventory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

namespace geom {
struct Frustum;
}

struct SavedContainerState {
    bool opened = false;
    float steelRemainingTons = 1.0f;
    bool weaponTaken = false;
    ItemId weaponItem = ItemId::None;
    std::vector<std::pair<ItemId, bool>> extraLoot;
};

class ShippingContainerSystem {
public:
    enum class LootZone {
        None = 0,
        WeaponsFactory,
        SouthBase,
        CentralTower,
        NorthBase,
    };

    struct LootEntry {
        ItemId id = ItemId::None;
        bool taken = false;
    };

    static constexpr float kHalfWidth = 2.7f;    // 5.4u wide
    static constexpr float kHalfLength = 6.8f;   // 13.6u long
    static constexpr float kHeight = 5.2f;       // 5.2u tall
    static constexpr float kWallThick = 0.36f;
    static constexpr float kInteractRange = 11.5f;

    struct Container {
        Vector3 position{};     // ground-center (y = floor elevation)
        float yaw = 0.0f;       // local +Z faces the front cargo doors
        float cosYaw = 1.0f;    // cached cos(yaw) (zero trig in collide/rayHit)
        float sinYaw = 0.0f;    // cached sin(yaw)
        BoundingBox worldBox{}; // conservative world-space AABB for broadphase
        Color bodyColor{};
        Color accentColor{};
        bool inWeaponsFactory = false;
        bool isLootable = false;
        LootZone lootZone = LootZone::None;
        bool opened = true;          // false for unopened loot crates
        float doorOpenFrac = 1.0f;   // 0 = sealed closed, 1 = doors swung wide open
        int factoryBuildingIdx = -1; // 0 = Handgun, 1 = Rifle, 2 = Rocket, -1 = other
        std::string label;
        float steelRemainingTons = 0.0f;
        ItemId weaponItem = ItemId::None;
        bool weaponTaken = true;
        std::vector<LootEntry> extraLoot;  // 1-2 Tier 2 robot parts in base/tower crates
        int lightId = -1;
    };

    struct PromptInfo {
        bool visible = false;
        int containerIndex = -1;
        std::string text;
    };

    ShippingContainerSystem() = default;
    ~ShippingContainerSystem();

    ShippingContainerSystem(const ShippingContainerSystem&) = delete;
    ShippingContainerSystem& operator=(const ShippingContainerSystem&) = delete;

    /** Populate open city/factory containers and the 3 unopened factory loot crates. */
    void configure(const CityLayout& layout, LightingSystem* lighting);
    void shutdown(LightingSystem* lighting);

    /** Animate opening cargo doors on looted containers. */
    void update(float dt);

    /** Push a robot circle out of container walls (hollow walk-in when open, solid when sealed). */
    void collide(Vector3& pos, float radius, float bodyTop = 6.5f) const;

    /** True when a ground-level nav cell overlaps a shipping container footprint. */
    [[nodiscard]] bool isBlockedXZ(const Vector3& pos, float radius,
                                   float levelY = 0.0f, float bodyTop = 6.5f) const;

    /** Raycast against container shells (laser & rocket cover). */
    [[nodiscard]] bool rayHit(const Ray& ray, float maxDistance,
                              float& hitDistOut,
                              Vector3* normalOut = nullptr) const;

    /** Query [E] interact prompt when player stands near an unopened/unlooted crate. */
    [[nodiscard]] PromptInfo queryPrompt(const Vector3& playerPos) const;

    /** Press [E] to open a sealed factory container and transfer Steel + Mk-II weapon. */
    bool tryInteract(const Vector3& playerPos, Inventory& inventory,
                     std::string* messageOut = nullptr,
                     LightingSystem* lighting = nullptr);

    /** Pre-bake static open shipping container VAOs during match loading. */
    void prewarmDrawCaches(const LightingSystem& lighting) const {
        ensureStaticCache(lighting);
    }

    /** Render all containers (static baked open containers + animated loot crates). */
    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos, float timeSec) const;

    /** Render additive glowing seal beacons on unopened/unlooted factory containers. */
    void drawEffects(const Vector3& cameraPos, float timeSec) const;

    /** Save / load persistence for the 3 lootable factory containers. */
    [[nodiscard]] std::vector<SavedContainerState> captureLootStates() const;
    void applyLootStates(const std::vector<SavedContainerState>& states,
                         LightingSystem* lighting = nullptr);

    [[nodiscard]] const std::vector<Container>& containers() const { return containers_; }
    [[nodiscard]] int openCityCount() const { return openCityCount_; }
    [[nodiscard]] int openFactoryYardCount() const { return openFactoryYardCount_; }
    [[nodiscard]] int lootableCount() const { return lootableCount_; }
    [[nodiscard]] int factoryLootableCount() const { return factoryLootableCount_; }
    [[nodiscard]] int zoneLootableCount(LootZone zone) const;

private:
    struct SpatialTile {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::unique_ptr<StaticCubeMeshCache> cache;
    };

    void ensureStaticCache(const LightingSystem& lighting) const;
    void buildSpatialQueryGrid();

    std::vector<Container> containers_;
    int openCityCount_ = 0;
    int openFactoryYardCount_ = 0;
    int lootableCount_ = 0;
    int factoryLootableCount_ = 0;

    // 64u XZ spatial hash for O(1) collide / isBlockedXZ / rayHit queries.
    static constexpr float kQueryCellSize = 64.0f;
    static constexpr float kRenderTileSize = 300.0f;
    float gridMinX_ = 0.0f;
    float gridMinZ_ = 0.0f;
    int gridCols_ = 0;
    int gridRows_ = 0;
    std::vector<std::vector<uint16_t>> queryCells_;
    mutable std::vector<uint32_t> queryVisitStamp_;
    mutable uint32_t queryStamp_ = 0;

    mutable std::vector<SpatialTile> staticTiles_;
    mutable bool openCacheBuilt_ = false;
};
