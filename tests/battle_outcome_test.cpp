#include "rules/battle_outcome.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;
void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated battle outcome fixture");
    return value;
}
void expect(std::istream& input, const std::string& token) {
    require(read<std::string>(input) == token, "Expected " + token);
}
bool boolean(std::istream& input) {
    const int value = read<int>(input);
    require(value == 0 || value == 1, "Invalid boolean");
    return value != 0;
}
CombatSnapshot empty_position() {
    CombatSnapshot state{{6,1},{},{}};
    state.tiles.resize(6);
    for (int id = 0; id < 6; ++id) {
        state.countries[id] = {};
        state.tiles[static_cast<std::size_t>(id)].active = true;
    }
    return state;
}
void assign(CombatSnapshot& state, int tile, int country) {
    state.tiles.at(static_cast<std::size_t>(tile)).country = country;
    state.countries.at(country).territory_order.push_back(tile);
}
void put_building(CombatTileSnapshot& tile, int type) {
    if (type >= 0) tile.construction = ConstructionSnapshot{type,1};
}
void embedded() {
    auto state = empty_position();
    assign(state,0,0);
    auto& tile = state.tiles[0];
    tile.objective = 1;
    tile.unit = CombatUnitSnapshot{};
    tile.unit->objective = 1;
    tile.unit->strength = 0;
    state.countries[0].survival_mode = 1;
    require(!country_is_defeated(state,0), "Zero-HP unit pointer was ignored before removal");
    require(country_objective_count(state,0) == 2, "Unit and tile objectives were collapsed");
    const auto stacked = battle_objective_markers(tile);
    require(stacked.area && stacked.unit, "A unit can occupy an objective area and also be an objective");
    auto& destination = state.tiles[1];
    tile.unit.swap(destination.unit);
    const auto origin_markers = battle_objective_markers(tile);
    const auto destination_markers = battle_objective_markers(destination);
    require(origin_markers.area && !origin_markers.unit, "An objective area must stay behind");
    require(!destination_markers.area && destination_markers.unit, "The unit marker must follow its unit");
    tile.unit.swap(destination.unit);
    tile.objective = 2;
    tile.unit->objective = -1;
    const auto unmarked = battle_objective_markers(tile);
    require(!unmarked.area && !unmarked.unit, "Non-one flags displayed as objectives");
    require(country_objective_count(state,0) == 0, "Non-one objective flag counted");
    state.countries[0].survival_mode = 0;
    tile.construction = ConstructionSnapshot{4,1};
    require(country_is_defeated(state,0), "Farm sustained building-only country");
    tile.construction->type = 3;
    require(!country_is_defeated(state,0), "Port failed to sustain building-only country");
    const auto transferred = transfer_defeated_country(state,0,1);
    require(transferred.removed_units == std::vector<int>{0}
            && transferred.territory_changes == std::vector<TerritoryChange>{{0,0,1}}
            && !state.tiles[0].unit, "Country transfer did not remove unit");
    // Reacquire references after the staged command replaces the snapshot.
    require(state.tiles[0].country == 1 && state.countries[0].territory_order.empty()
            && state.countries[1].territory_order == std::vector<int>{0}, "Transfer left stale ownership");
    const auto owned_before = state.countries[1].territory_order;
    bool rejected = false;
    try { (void)transfer_defeated_country(state,1,1); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected && state.countries[1].territory_order == owned_before, "Self-transfer corrupted country");

    state = empty_position();
    for (int id = 2; id < 6; ++id) state.countries.erase(id);
    assign(state,0,0);
    assign(state,1,1);
    state.countries[0].relationship_group = 1;
    state.countries[1].relationship_group = 2;
    state.countries[1].ai_controlled = true;
    state.tiles[0].unit = CombatUnitSnapshot{};
    state.tiles[1].unit = CombatUnitSnapshot{};
    state.tiles[0].objective = 1;
    state.tiles[1].objective = 1;
    BattleRulesContext context{1,5,5,0,{}};
    require(!refresh_battle_result(state,context) && !context.player_won, "Limit round ended too early");
    context.round = 6;
    require(refresh_battle_result(state,context) && context.player_won == false, "Exceeded round limit did not lose");
    context.round = 5;
    require(!refresh_battle_result(state,context) && context.player_won == false, "Ongoing check cleared prior result");
    context.player_won.reset();
    state.tiles[1].objective = 0;
    require(refresh_battle_result(state,context) && context.player_won == true, "Enemy objective removal did not win");
    context.victory_mode = 1;
    context.player_won.reset();
    require(!refresh_battle_result(state,context), "Elimination-only mode applied objective victory");
    state.countries[1].relationship_group = 1;
    require(refresh_battle_result(state,context) && context.player_won == true, "Allied AI blocked elimination victory");
}
void original(std::istream& input) {
    expect(input,"EW4-OUTCOME");
    require(read<int>(input) == 1, "Unsupported fixture version");
    expect(input,"LIB");
    expect(input,"9bad696c7f3b2aa943e778cd11255eebf2c1c492ccc747383f9559f287b26b2b");
    expect(input,"QUERIES");
    require(read<int>(input) == 480, "Missing query observations");
    for (int index = 0; index < 480; ++index) {
        expect(input,"QUERY");
        auto state = empty_position();
        assign(state,0,0);
        state.countries[0].survival_mode = read<int>(input);
        const bool occupied = boolean(input);
        auto& tile = state.tiles[0];
        put_building(tile,read<int>(input));
        tile.objective = read<int>(input);
        const int unit_objective = read<int>(input);
        if (occupied) {
            tile.unit = CombatUnitSnapshot{};
            tile.unit->objective = unit_objective;
        }
        const bool expected_defeat = boolean(input);
        const int expected_objectives = read<int>(input);
        require(country_is_defeated(state,0) == expected_defeat, "Defeat query differs at " + std::to_string(index));
        require(country_objective_count(state,0) == expected_objectives, "Objective query differs at " + std::to_string(index));
        require(read<int>(input) == unit_objective && read<int>(input) == 3, "Original stored objective/cooldown evidence differs");
    }
    expect(input,"OUTCOMES");
    require(read<int>(input) == 3840, "Missing outcome observations");
    for (int index = 0; index < 3840; ++index) {
        expect(input,"OUTCOME");
        BattleRulesContext context;
        context.game_mode = read<int>(input);
        context.victory_mode = read<int>(input);
        context.round = read<int>(input);
        context.round_limit = read<int>(input);
        const int prior = read<int>(input);
        require(prior >= -1 && prior <= 1, "Invalid prior result");
        if (prior >= 0) context.player_won = prior == 1;
        auto state = empty_position();
        for (int id = 0; id < 6; ++id) {
            expect(input,"COUNTRY");
            auto& country = state.countries[id];
            country.relationship_group = read<int>(input);
            country.ai_controlled = boolean(input);
            country.survival_mode = read<int>(input);
            country.local_player = boolean(input);
            const bool owned = boolean(input);
            const bool occupied = boolean(input);
            const int structure = read<int>(input);
            const int tile_objective = read<int>(input);
            const int unit_objective = read<int>(input);
            if (owned) {
                assign(state,id,id);
                auto& tile = state.tiles[static_cast<std::size_t>(id)];
                put_building(tile,structure);
                tile.objective = tile_objective;
                if (occupied) {
                    tile.unit = CombatUnitSnapshot{};
                    tile.unit->objective = unit_objective;
                }
            }
        }
        expect(input,"RESULT");
        const bool ended = boolean(input);
        const bool flag = boolean(input);
        const bool won = boolean(input);
        const bool actual = refresh_battle_result(state,context);
        require(actual == ended && context.player_won.has_value() == flag
                && context.player_won.value_or(false) == won, "Outcome differs at " + std::to_string(index));
    }
    expect(input,"TRANSFERS");
    require(read<int>(input) == 64, "Missing transfer observations");
    for (int index = 0; index < 64; ++index) {
        expect(input,"TRANSFER");
        require(read<int>(input) == index / 2, "Transfer profile order differs");
        const int recipient = read<int>(input);
        require(recipient == (index % 2 ? 1 : -1), "Transfer recipient order differs");
        auto state = empty_position();
        for (const int id : {4,0,3,1}) assign(state,id,0);
        for (const int id : {5,2}) assign(state,id,1);
        for (auto& tile : state.tiles) {
            expect(input,"TILE");
            tile.terrain_id = read<int>(input);
            put_building(tile,read<int>(input));
            if (boolean(input)) tile.unit = CombatUnitSnapshot{};
        }
        std::vector<int> removed;
        for (int id : {4,0,3,1}) if (state.tiles[static_cast<std::size_t>(id)].unit) removed.push_back(id);
        const auto result = transfer_defeated_country(state,0,recipient == -1 ? std::nullopt : std::optional<int>{recipient});
        require(result.removed_units == removed, "Removal order differs");
        for (const auto& tile : state.tiles) {
            expect(input,"AFTER");
            const int owner = read<int>(input);
            require(tile.country.value_or(-1) == owner && tile.unit.has_value() == boolean(input),
                    "Transferred tile differs at " + std::to_string(index));
        }
        for (int country = 0; country < 2; ++country) {
            expect(input,"ORDER");
            const int size = read<int>(input);
            require(size >= 0 && size <= 6, "Invalid territory count");
            std::vector<int> order;
            for (int item = 0; item < size; ++item) order.push_back(read<int>(input));
            require(state.countries[country].territory_order == order, "Transferred territory order differs");
        }
    }
    expect(input,"END");
    std::string extra;
    require(!(input >> extra), "Trailing fixture content");
    std::cout << "480 original country/objective queries; 3840 outcome checks; 64 ordered transfers matched\n";
}
} // namespace
int main(int argc, char** argv) {
    try {
        embedded();
        if (argc == 2) {
            std::ifstream input(argv[1]);
            require(input.good(), "Cannot open outcome observations");
            original(input);
        } else if (argc != 1) throw std::invalid_argument("Usage: battle-outcome-test [observations]");
        std::cout << "Country defeat, territory transfer and outcome assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
