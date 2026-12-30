/**
 * BasementStorageSystem — West Basement Storage Vault racks & 8 interactable
 * Storage Containers (4 along the South rack wall, 4 along the North rack wall).
 *
 * Each storage container has 10 inventory slots and a 10.0-ton weight limit
 * (reusing Inventory so multi-slot heavy mech parts such as 4t/4-slot Arms,
 * 5t/5-slot Legs, and 4t/4-slot Reactors behave identically inside storage).
 */

#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "rpg/Inventory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

struct SavedStorageContainer {
    std::array<InventorySlot, Inventory::kSlotCount> slots{};
};

class BasementStorageSystem {
public:
    static constexpr int kContainersPerWall = 4;
    static constexpr int kContainerCount = kContainersPerWall * 2;  // 4 South + 4 North = 8
    static constexpr float kInteractRange = 13.5f;

    struct ContainerUnit {
        int index = 0;
        bool northWall = false;
        Vector3 position{};       // center of container on lower rack shelf
        Vector3 interactPos{};    // aisle-front interaction point
        Inventory storage;        // 10 slots, 10.0 tons max
    };

    struct PromptInfo {
        bool visible = false;
        int containerIndex = -1;
        std::string text;
    };

    BasementStorageSystem() = default;
    ~BasementStorageSystem() = default;

    BasementStorageSystem(const BasementStorageSystem&) = delete;
    BasementStorageSystem& operator=(const BasementStorageSystem&) = delete;

    /** Pre-bake static rack container VAOs during match loading. */
    void prewarmDrawCaches() const;

    /** Configure rack container placements from the BasementSpec. */
    void configure(const BasementSpec& basement);
    /** Empty all storage containers and close any open modal. */
    void resetAll();

    [[nodiscard]] bool enabled() const { return enabled_; }
    [[nodiscard]] int containerCount() const { return enabled_ ? kContainerCount : 0; }
    [[nodiscard]] const ContainerUnit& container(int index) const {
        return containers_[static_cast<size_t>(std::clamp(index, 0, kContainerCount - 1))];
    }
    [[nodiscard]] ContainerUnit& containerMutable(int index) {
        return containers_[static_cast<size_t>(std::clamp(index, 0, kContainerCount - 1))];
    }

    /** Find the closest rack storage container the player can open with [E]. */
    [[nodiscard]] PromptInfo queryPrompt(const Vector3& playerPos,
                                         const Vector3& cameraPos,
                                         const Vector3& cameraDir) const;

    /** Modal open/close controls. */
    void openContainer(int index);
    void closeModal();
    [[nodiscard]] bool isModalOpen() const {
        return openContainerIdx_ >= 0 && openContainerIdx_ < kContainerCount;
    }
    [[nodiscard]] int openContainerIndex() const { return openContainerIdx_; }

    /** Programmatic / UI item transfers between Player Inventory and a Storage Container. */
    bool transferFromPlayer(int containerIdx, int playerInvSlot, Inventory& playerInventory,
                            std::string* messageOut = nullptr);
    bool transferToPlayer(int containerIdx, int containerSlot, Inventory& playerInventory,
                          std::string* messageOut = nullptr);

    /** Handle mouse/keyboard input while the Storage Container overlay is open. */
    void updateUi(Inventory& playerInventory, std::string* messageOut = nullptr);

    /** Draw all lower-tier interactable containers & upper-tier rack crates (before endWorldPass). */
    void drawWorld(const LightingSystem& lighting, float timeSec) const;
    /** Draw subtle additive LED status strips on the front of each rack container. */
    void drawEffects(float timeSec) const;
    /** Draw the 2D Storage Container overlay side-by-side with Cargo Inventory. */
    void drawUi(const Inventory& playerInventory) const;

    /** Save / load persistence for all 8 storage containers. */
    [[nodiscard]] std::vector<SavedStorageContainer> captureState() const;
    void applyState(const std::vector<SavedStorageContainer>& saved);

private:
    struct Layout {
        Rectangle panel{};
        Rectangle closeBtn{};
        Rectangle slots[Inventory::kSlotCount]{};
    };

    [[nodiscard]] Layout computeLayout() const;
    [[nodiscard]] int hitTestContainerSlot(const Layout& lay, Vector2 mouse) const;
    static bool transferSlotBetween(Inventory& src, int srcSlotIdx, Inventory& dst,
                                    const char* dstName, std::string* messageOut);

    bool enabled_ = false;
    float floorY_ = -24.0f;
    std::array<ContainerUnit, kContainerCount> containers_{};
    int openContainerIdx_ = -1;
    std::string statusMsg_;
    bool statusError_ = false;
    mutable std::unique_ptr<StaticCubeMeshCache> staticCache_;
    mutable bool cacheBuilt_ = false;
};
