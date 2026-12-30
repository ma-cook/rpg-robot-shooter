#pragma once

#include <array>
#include <optional>

#include "common.hpp"
#include "core/MatchConfig.hpp"

enum class SkirmishAction {
    None,
    Start,
    Back,
};

class SkirmishMenu {
public:
    SkirmishMenu();

    SkirmishAction update();
    void draw() const;

    [[nodiscard]] MatchConfig config() const;

    // Programmatic slot configuration helpers (also used by automated smoke tests).
    void setMode(MatchMode mode) { mode_ = (mode == MatchMode::FFA) ? MatchMode::FFA : MatchMode::Team; }
    void setAlliedSlot(int slotIndex, std::optional<SkirmishRobotClass> cls);
    void setEnemySlot(int slotIndex, std::optional<SkirmishRobotClass> cls);
    void setFfaSlot(int slotIndex, std::optional<SkirmishRobotClass> cls);

private:
    struct SlotRowLayout {
        Rectangle rowRect{};
        Rectangle openBtn{};
        std::array<Rectangle, kSkirmishRobotClassCount> classBtns{};
    };

    struct ScreenLayout {
        float cx = 0.0f;
        float bottom = 0.0f;
        Rectangle modeTeam{};
        Rectangle modeFfa{};
        Rectangle leftPanel{};
        Rectangle rightPanel{};
        Rectangle ffaPanel{};
        Rectangle playerRow{};
        std::array<SlotRowLayout, kMaxTeamAlliedAi> alliedRows{};
        std::array<SlotRowLayout, kMaxTeamEnemyAi> enemyRows{};
        std::array<SlotRowLayout, kMaxAiRobots> ffaRows{};
        Rectangle startBtn{};
        Rectangle backBtn{};
    };

    [[nodiscard]] ScreenLayout computeLayout() const;
    [[nodiscard]] bool hovered(const Rectangle& rect) const;
    [[nodiscard]] bool clicked(const Rectangle& rect) const;
    [[nodiscard]] int countFilledAllies() const;
    [[nodiscard]] int countFilledEnemies() const;
    [[nodiscard]] int countFilledFfa() const;

    MatchMode mode_ = MatchMode::Team;
    std::array<std::optional<SkirmishRobotClass>, kMaxTeamAlliedAi> alliedSlots_{};
    std::array<std::optional<SkirmishRobotClass>, kMaxTeamEnemyAi> enemySlots_{};
    std::array<std::optional<SkirmishRobotClass>, kMaxAiRobots> ffaSlots_{};
};
