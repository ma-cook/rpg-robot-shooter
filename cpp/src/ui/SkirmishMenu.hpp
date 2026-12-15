#pragma once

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

    [[nodiscard]] MatchConfig config() const { return config_.normalized(); }

private:
    [[nodiscard]] bool hovered(const Rectangle& rect) const;
    [[nodiscard]] bool clicked(const Rectangle& rect) const;
    [[nodiscard]] int maxAlliedAi() const;

    MatchConfig config_{};
    Rectangle modeFfa_{};
    Rectangle modeTeam_{};
    Rectangle ffaMinus_{};
    Rectangle ffaPlus_{};
    Rectangle alliedMinus_{};
    Rectangle alliedPlus_{};
    Rectangle enemyMinus_{};
    Rectangle enemyPlus_{};
    Rectangle start_{};
    Rectangle back_{};
};
