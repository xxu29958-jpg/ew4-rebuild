#include "rules/headquarters.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace ew4::rules {
bool owns_commander(const HeadquartersState &headquarters, int id) {
    return std::find(headquarters.commander_roster.begin(), headquarters.commander_roster.end(), id) !=
           headquarters.commander_roster.end();
}
bool return_headquarters_commander(CombatUnitSnapshot &unit, HeadquartersState *headquarters) {
    if (!unit.commander || !unit.commander->headquarters_owned)
        return true;
    const auto id = unit.commander->definition_id;
    if (!headquarters || !owns_commander(*headquarters, id) || headquarters->reserve_commanders.contains(id))
        return false;
    headquarters->reserve_commanders.emplace(id, *unit.commander);
    unit.commander.reset();
    return true;
}
void validate_commander_ownership(const CombatSnapshot &position, const HeadquartersState &headquarters) {
    std::set<int> expected(headquarters.commander_roster.begin(), headquarters.commander_roster.end());
    if (expected.size() != headquarters.commander_roster.size() || expected.size() > 12)
        throw std::invalid_argument("Invalid HQ commander roster");
    const auto consume = [&](const CommanderSnapshot &commander) {
        if (!commander.headquarters_owned || expected.erase(commander.definition_id) != 1)
            throw std::invalid_argument("Missing or duplicate HQ commander owner");
    };
    for (const auto &[id, commander] : headquarters.reserve_commanders) {
        if (id != commander.definition_id)
            throw std::invalid_argument("HQ commander key mismatch");
        consume(commander);
    }
    for (const auto &tile : position.tiles)
        if (tile.unit && tile.unit->commander && tile.unit->commander->headquarters_owned)
            consume(*tile.unit->commander);
    if (!expected.empty())
        throw std::invalid_argument("Lost HQ commander state");
}
} // namespace ew4::rules
