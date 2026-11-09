#include "reference/battle_data.hpp"
#include "file_bytes.hpp"

#include <algorithm>
#include <iostream>
#include <map>

namespace {
using namespace ew4::reference;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

const ArmyRecord& commander_army(const BattleData& battle, int commander) {
    const auto found = std::find_if(battle.armies.begin(), battle.armies.end(),
                                   [&](const auto& army){ return army.commander_id() == commander; });
    require(found != battle.armies.end(), "Missing commander " + std::to_string(commander));
    return *found;
}

void resource_check(const BattleData& battle, int money, int industry, int food) {
    require(!battle.countries.empty(), "Missing country records");
    const auto& france = battle.countries[0];
    require(france.country_name() == "fra" && france.money() == money
            && france.industry() == industry && france.food() == food,
            "France resources differ from original UI readback");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: reference-corpus-test <frozen assets directory> <original-01 runtime directory>\n";
        return 2;
    }
    try {
        const std::filesystem::path assets(argv[1]);
        const std::filesystem::path runtime(argv[2]);
        const auto europe = read_world_map(ew4::tools::read_file(assets / "europe.bin"));
        const auto america = read_world_map(ew4::tools::read_file(assets / "america.bin"));
        require(europe.width == 79 && europe.height == 68 && america.width == 55 && america.height == 76,
                "Frozen world geometry differs");
        const std::map<int, const WorldMap*> worlds{{1,&europe},{2,&america}};
        std::vector<std::filesystem::path> scenarios;
        for (const auto& entry : std::filesystem::directory_iterator(assets)) {
            if (entry.is_regular_file() && entry.path().extension() == ".btl") scenarios.push_back(entry.path());
        }
        std::sort(scenarios.begin(), scenarios.end());
        require(scenarios.size() == 101, "Expected all 101 frozen BTL files; partial corpus cannot pass");
        std::size_t armies = 0;
        for (const auto& path : scenarios) {
            try {
                const auto battle = read_battle_data(ew4::tools::read_file(path), PayloadKind::scenario);
                require(worlds.contains(battle.header.map_id()), "Unknown world map id");
                validate_battle_references(battle, *worlds.at(battle.header.map_id()));
                for (const auto& country : battle.countries) require(!country.saved_extension, "BTL acquired save-only state");
                armies += battle.armies.size();
            } catch (const std::exception& error) {
                throw std::runtime_error(path.filename().string() + ": " + error.what());
            }
        }
        const auto scenario = read_battle_data(ew4::tools::read_file(assets / "campaign1_01.btl"), PayloadKind::scenario);
        require(scenario.countries.size() == 5 && scenario.armies.size() == 36 && scenario.tile_overlays.size() == 55,
                "Toulon initial records differ from independent binary audit");
        resource_check(scenario, 200, 100, 200);
        const auto first = read_saved_battle(ew4::tools::read_file(runtime / "game1-initial.sav"));
        const auto second = read_saved_battle(ew4::tools::read_file(runtime / "game2-round2.sav"));
        validate_battle_references(first.battle, europe);
        validate_battle_references(second.battle, europe);
        require(first.header.game_round == 1 && second.header.game_round == 2, "Rounds differ from original pause UI");
        resource_check(first.battle, 200, 100, 200);
        resource_check(second.battle, 306, 117, 239);
        require(first.battle.countries[0].saved_extension.has_value()
                && second.battle.countries[0].saved_extension.has_value(), "Save state extension missing");
        // Expectations from the independent raw-record audit, not game formulas.
        // Record order changes after movement: compare by commander, never index.
        require(commander_army(first.battle,13302).tile_id() == 2779
                && commander_army(second.battle,13302).tile_id() == 2781, "Observed commander movement lost");
        require(commander_army(first.battle,2401).stored_strength() == 216
                && commander_army(second.battle,2401).stored_strength() == 183
                && commander_army(second.battle,2401).stored_max_strength() == 216, "Observed stored strength change lost");
        require(first.battle.armies.size() == 36 && second.battle.armies.size() == 36, "Army count changed during decode");
        std::cout << "PASS: 101 BTL files, " << armies << " army records, 2 world maps, 2 observed saves; "
                  << "exact lengths, country/tile references, UI resources/rounds, raw unit changes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
