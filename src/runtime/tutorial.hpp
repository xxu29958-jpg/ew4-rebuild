#pragma once
#include "runtime/game_state.hpp"
#include <istream>
#include <optional>
#include <vector>

namespace ew4::runtime {
// Script progression is independent of rendering. Area/card/market actions still
// run through the normal game rules; a UI acknowledgement cannot simulate them.
struct TutorialCommand {
    std::string name, target;
    int id = -1, row = -1, x = 0, y = 0, width = 0, height = 0;
    bool operator==(const TutorialCommand &) const = default;
};
struct Tutorial {
    std::string scenario_file;
    std::vector<TutorialCommand> commands;
    std::size_t cursor = 0;
    int text = -1, focus = -1;
    unsigned focus_sequence = 0;
    std::optional<TutorialCommand> highlight;
    bool finished = false;

    static Tutorial read(std::istream &);
    void advance(GameState &, int &selected);
    bool accepts(std::string_view event, std::string_view target, int value) const;
    bool acknowledge(std::string_view event, std::string_view target, int value, GameState &, int &selected);
    const TutorialCommand &waiting() const;
};
} // namespace ew4::runtime
