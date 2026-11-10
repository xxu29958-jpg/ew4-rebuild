#include "runtime/tutorial.hpp"
#include <iomanip>
#include <set>
#include <stdexcept>

namespace ew4::runtime {
Tutorial Tutorial::read(std::istream &input) {
    std::string magic;
    int version = 0, count = 0;
    if (!(input >> magic >> version >> count) || magic != "EW4-TUTORIAL" || version != 1 || count <= 0 ||
        count > 4096)
        throw std::invalid_argument("Invalid tutorial script header");
    const std::set<std::string> names = {
        "rand seed",    "show text",  "hide text",   "wait touch", "wait area",  "wait ui",     "draw rect",
        "draw ui rect", "clear rect", "moveto area", "sel area",   "unsel area", "wait action", "exit"};
    Tutorial result;
    for (int i = 0; i < count; ++i) {
        TutorialCommand c;
        if (!(input >> std::quoted(c.name) >> c.id >> c.row >> c.x >> c.y >> c.width >> c.height >>
              std::quoted(c.target)) ||
            !names.contains(c.name))
            throw std::invalid_argument("Invalid tutorial command " + std::to_string(i));
        if ((c.name == "wait ui" || c.name == "draw ui rect") && c.target.empty())
            throw std::invalid_argument("Missing tutorial UI target");
        if ((c.name == "wait area" || c.name == "sel area" || c.name == "moveto area" ||
             c.name == "draw rect") &&
            c.id < 0)
            throw std::invalid_argument("Missing tutorial area");
        if (c.name == "show text" && (c.id < 1 || c.id > 33))
            throw std::invalid_argument("Unknown tutorial dialogue");
        result.commands.push_back(std::move(c));
    }
    input >> std::ws;
    if (!input.eof() || result.commands.back().name != "exit")
        throw std::invalid_argument("Invalid tutorial ending");
    return result;
}

const TutorialCommand &Tutorial::waiting() const { return commands.at(cursor); }

void Tutorial::advance(GameState &game, int &selected) {
    while (!finished && cursor < commands.size()) {
        const auto &c = commands[cursor];
        if (c.name.starts_with("wait "))
            return;
        if (c.name == "rand seed")
            game.battle_random.seed(c.id);
        else if (c.name == "show text")
            text = c.id;
        else if (c.name == "hide text")
            text = -1;
        else if (c.name == "draw rect" || c.name == "draw ui rect")
            highlight = c;
        else if (c.name == "clear rect")
            highlight.reset();
        else if (c.name == "moveto area") {
            game.position.grid.require_tile(c.id);
            focus = c.id;
            ++focus_sequence;
        } else if (c.name == "sel area") {
            game.position.grid.require_tile(c.id);
            selected = c.id;
        } else if (c.name == "unsel area")
            selected = -1;
        else if (c.name == "exit") {
            finished = true;
            text = -1;
            highlight.reset();
            return;
        }
        ++cursor;
    }
}

bool Tutorial::accepts(std::string_view event, std::string_view target, int value) const {
    if (finished || cursor >= commands.size())
        return false;
    const auto &c = waiting();
    return (c.name == "wait touch" && event == "touch") || (c.name == "wait action" && event == "ready") ||
           (c.name == "wait area" && event == "area" && value == c.id) ||
           (c.name == "wait ui" && event == "ui" && target == c.target && value == c.row);
}

bool Tutorial::acknowledge(std::string_view event, std::string_view target, int value, GameState &game,
                           int &selected) {
    if (!accepts(event, target, value))
        return false;
    ++cursor;
    advance(game, selected);
    return true;
}
} // namespace ew4::runtime
