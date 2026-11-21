#include "content/combat_position.hpp"
#include "file_bytes.hpp"
#include "rules/battle_turn.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
using namespace ew4;
using Path = std::filesystem::path;

class Reference {
public:
    explicit Reference(const Path& path) : input(path) {
        if (!input) throw std::runtime_error("Cannot open frozen script witness");
    }
    void expect(const std::string& actual) {
        ++line;
        std::string expected;
        if (!std::getline(input, expected)) throw std::runtime_error("Missing reference row: " + actual);
        if (expected != actual) {
            throw std::runtime_error("Script reference row " + std::to_string(line)
                + " differs\noriginal: " + expected + "\nC++: " + actual);
        }
    }
    void finish() {
        expect("END");
        if (input.peek() != std::ifstream::traits_type::eof())
            throw std::runtime_error("Unexpected trailing script reference data");
    }
private:
    std::ifstream input;
    std::size_t line = 0;
};

void check_order(const rules::CombatUnitSnapshot& initial, const rules::CombatCountrySnapshot& country,
                 const rules::CombatDefinitions& definitions, int tile, Reference& reference) {
    std::ostringstream row;
    const int deadline = initial.behavior_round;
    row << "ORDER " << tile << ' ' << initial.behavior << ' ' << initial.pending_behavior << ' ' << deadline;
    const auto step = [&](rules::CombatUnitSnapshot& unit, int round) {
        const int previous_deadline = unit.behavior_round;
        auto refresh = rules::begin_unit_turn(unit, definitions, country, round);
        if (refresh.scheduled_behavior_applied != (previous_deadline > 0 && unit.behavior_round == 0))
            throw std::runtime_error("AI order publication disagrees with its deadline");
        row << ' ' << unit.behavior << ' ' << unit.behavior_round;
    };
    for (int round : {deadline - 1, deadline, deadline + 1}) {
        auto unit = initial;
        step(unit, round);
        if (round == deadline) step(unit, round + 1);
    }
    reference.expect(row.str());
}

std::size_t check_round(const rules::CombatSnapshot& initial, const rules::BattleRulesContext& setup,
                        const rules::CombatDefinitions& definitions, int round, Reference& reference) {
    constexpr std::array<std::uint64_t,4> seeds{0, 1, 0x1234, std::numeric_limits<std::uint64_t>::max()};
    std::size_t batches = 0;
    const auto human = std::find_if(initial.countries.begin(), initial.countries.end(),
        [](const auto& country) { return !country.second.ai_controlled; });
    if (human == initial.countries.end()) throw std::runtime_error("No player to receive the scripted turn");
    for (const auto seed : seeds) {
        auto position = initial;
        auto battle = setup;
        battle.round = round;
        rules::BattleRandom random;
        random.restore_state(seed);
        rules::BattleTurnCursor cursor{human->first};
        auto batch = rules::begin_battle_turn(position, definitions, battle, cursor, random).events;
        const auto opening_balance = position.countries.at(human->first).resources;
        if (cursor.prompt == rules::TurnPrompt::round_notice)
            batch = rules::acknowledge_turn_prompt(position, definitions, battle, cursor, random);
        for (std::size_t step = 0; ; ++step) {
            if (step > setup.events.size()) throw std::runtime_error("Script did not finish");
            if (cursor.dialogue != batch.dialogue ||
                cursor.prompt != (batch.dialogue ? rules::TurnPrompt::dialogue : rules::TurnPrompt::none) ||
                position.countries.at(human->first).resources != opening_balance)
                throw std::runtime_error("Dialogue handoff changed player income or disagrees with the round cursor");
            std::ostringstream row;
            row << "BATCH " << round << ' ' << seed << ' ' << batch.dialogue.value_or(-1) << ' '
                << random.state() << ' ' << batch.consumed_events.size();
            for (int event : batch.consumed_events) row << ' ' << event;
            row << " FIRE";
            for (std::size_t tile = 0; tile < position.tiles.size(); ++tile) {
                if (position.tiles[tile].fire != 0) row << ' ' << tile << ' ' << position.tiles[tile].fire;
            }
            reference.expect(row.str());
            ++batches;
            if (!batch.dialogue) break;
            batch = rules::acknowledge_turn_prompt(position, definitions, battle, cursor, random);
        }
    }
    return batches;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 4) throw std::invalid_argument("Expected frozen assets, combat catalog and native script witness");
        const Path assets(argv[1]);
        std::ifstream catalog_stream(argv[2]);
        const auto catalog = content::read_combat_catalog(catalog_stream);
        Reference reference(argv[3]);
        reference.expect("EW4-CLASSIC-SCRIPTS 1");
        std::vector<Path> paths;
        for (const auto& entry : std::filesystem::directory_iterator(assets))
            if (entry.path().extension() == ".btl") paths.push_back(entry.path());
        std::sort(paths.begin(), paths.end());
        std::size_t orders = 0, batches = 0, script_rounds = 0;
        for (const auto& path : paths) {
            const auto name = path.filename().string();
            reference.expect("SCENARIO " + name);
            const auto battle = reference::read_battle_data(tools::read_file(path), reference::PayloadKind::scenario);
            const auto world_path = assets / reference::classic_world_map_filename(battle.header.map_id());
            const auto world = reference::read_world_map(tools::read_file(world_path));
            const auto position = content::initialize_combat_snapshot(battle, world, catalog);
            for (const auto& army : battle.armies) {
                const auto& tile = position.tiles.at(army.tile_id());
                const auto& unit = tile.unit.value();
                if (unit.behavior_round <= 0) continue;
                check_order(unit, position.countries.at(tile.country.value()), catalog.definitions, army.tile_id(), reference);
                ++orders;
            }
            const int mode = name.starts_with("conquest") ? 2 : name.starts_with("tutorial") ? 4 : 1;
            const auto setup = content::initialize_battle_rules(battle, mode, 1);
            std::set<int> rounds;
            for (const auto& event : setup.events)
                if (!event.consumed && event.trigger_kind == 2 && event.effect == 5) rounds.insert(event.condition_word);
            for (int round : rounds) batches += check_round(position, setup, catalog.definitions, round, reference);
            script_rounds += rounds.size();
        }
        reference.finish();
        if (paths.size() != 101 || orders != 2007 || script_rounds != 21)
            throw std::runtime_error("Incomplete frozen scenario corpus");
        std::cout << paths.size() << " scenarios, " << orders << " scheduled orders x 4 transitions, "
                  << script_rounds << " scripted fire rounds x 4 seeds, " << batches << " batches matched\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
