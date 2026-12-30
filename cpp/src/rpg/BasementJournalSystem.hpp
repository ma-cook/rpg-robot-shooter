/**
 * BasementJournalSystem — East Basement Command & Monitor Room interactive
 * console ([E]) and Pilot Journal menu (empty placeholder ready for future
 * mission logs & intel entries), plus subtle console & Medium Bay beacons.
 */

#pragma once

#include <string>
#include <vector>

#include "common.hpp"
#include "world/CityLayout.hpp"

class BasementJournalSystem {
public:
    struct JournalEntry {
        std::string title;
        std::string subtitle;
        std::string body;
    };

    struct PromptInfo {
        bool visible = false;
        std::string text;
    };

    BasementJournalSystem() = default;
    ~BasementJournalSystem() = default;

    BasementJournalSystem(const BasementJournalSystem&) = delete;
    BasementJournalSystem& operator=(const BasementJournalSystem&) = delete;

    /** Configure room coordinates from BasementSpec. */
    void configure(const BasementSpec& basement);

    [[nodiscard]] bool enabled() const { return enabled_; }
    [[nodiscard]] bool isModalOpen() const { return open_; }
    [[nodiscard]] size_t entryCount() const { return entries_.size(); }
    [[nodiscard]] const std::vector<JournalEntry>& entries() const { return entries_; }

    void openJournal();
    void closeJournal();

    /** Query [E] interaction prompt when standing near the Command Room consoles. */
    [[nodiscard]] PromptInfo queryPrompt(const Vector3& playerPos) const;

    /** Handle mouse/keyboard input while the Journal menu is open. */
    void updateUi();

    /** Draw subtle additive console glow & Medium Construction Bay standby beacon. */
    void drawEffects(float timeSec) const;

    /** Draw the 2D Journal menu overlay when open. */
    void drawUi() const;

private:
    struct Layout {
        Rectangle panel{};
        Rectangle closeBtn{};
        Rectangle listPane{};
        Rectangle detailPane{};
    };

    [[nodiscard]] Layout computeLayout() const;

    bool enabled_ = false;
    bool hasMediumBay_ = false;
    float floorY_ = -24.0f;
    float roomMinX_ = 100.0f;
    float roomMaxX_ = 164.0f;
    float roomMinZ_ = -26.0f;
    float roomMaxZ_ = 62.0f;
    Vector3 consolePos_{150.0f, -24.0f, 18.0f};
    Vector3 mediumBeaconPos_{125.0f, -24.0f, -104.5f};

    bool open_ = false;
    int selectedIndex_ = -1;
    std::vector<JournalEntry> entries_;  // empty for now
};
