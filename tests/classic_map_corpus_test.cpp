#include "content/combat_position.hpp"
#include "rules/battle_outcome.hpp"
#include "file_bytes.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Path = std::filesystem::path;

void require(bool condition, const std::string& description) {
    if (!condition) throw std::runtime_error(description);
}

struct Totals {
    std::size_t cells{};
    std::size_t active{};
    std::size_t ground{};
    std::size_t units{};
    std::size_t unit_only{};
};

void validate(const Path& scenario, const Path& assets, const ew4::content::CombatCatalog& catalog,
              std::map<int, std::size_t>& maps, Totals& sums) {
    const auto bytes = ew4::tools::read_file(scenario);
    const auto battle = ew4::reference::read_battle_data(bytes, ew4::reference::PayloadKind::scenario);
    const auto& header = battle.header;
    const int map_id = header.map_id();
    const auto expected_map = map_id == 1 ? "europe.bin" : map_id == 2 ? "america.bin" : "";
    require(expected_map[0] != '\0', "unknown original map id");
    require(ew4::reference::classic_world_map_filename(map_id) == std::string(expected_map), "incorrect map selection");
    const auto world = ew4::reference::read_world_map(ew4::tools::read_file(assets / expected_map));
    const int expected_width = map_id == 1 ? 79 : 55;
    const int expected_height = map_id == 1 ? 68 : 76;
    require(world.width == expected_width && world.height == expected_height, "incorrect original world bounds");
    const auto position = ew4::content::initialize_combat_snapshot(battle, world, catalog);
    require(position.tiles.size() == world.cells.size(), "incorrect tile count");
    std::vector<bool> ground(world.cells.size());
    std::vector<bool> units(world.cells.size());
    for (const auto& record : battle.tile_overlays) ground.at(record.tile_id()) = record.raw[10] == std::byte{1};
    for (const auto& record : battle.armies) units.at(record.tile_id()) = record.raw[19] == std::byte{1};
    for (std::size_t index = 0; index < world.cells.size(); ++index) {
        const auto& cell = world.cells[index];
        const auto& tile = position.tiles[index];
        const int local_x = static_cast<int>(index % world.width) - header.origin_x();
        const int local_y = static_cast<int>(index / world.width) - header.origin_y();
        const bool active = local_x >= 0 && local_y >= 0 && local_x < header.width() && local_y < header.height();
        const int owner = active ? static_cast<int>(battle.ownership.at(local_y * header.width() + local_x)) : -1;
        const auto markers = ew4::rules::battle_objective_markers(tile);
        const std::string where = " at world tile " + std::to_string(index);
        require(tile.active == active, "playable bounds differ" + where);
        require((owner < 0 && !tile.country) || (owner >= 0 && tile.country && *tile.country == owner), "ownership differs" + where);
        require(tile.terrain_id == static_cast<unsigned char>(cell[0]), "terrain differs" + where);
        require(tile.river_edges == static_cast<unsigned char>(cell[8]), "river edges differ" + where);
        require(tile.sea_blocked_edges == static_cast<unsigned char>(cell[9]), "sea edges differ" + where);
        require(markers.area == ground[index] && markers.unit == units[index], "objective differs" + where);
        ++sums.cells;
        sums.active += active;
        sums.ground += ground[index];
        sums.units += units[index];
        sums.unit_only += units[index] && !ground[index];
    }
    ++maps[map_id];
}
}

int main(int argc, char** argv) {
    try {
        require(argc == 3, "usage: classic-map-corpus-test ORIGINAL_ASSETS COMBAT_CATALOG");
        const Path assets(argv[1]);
        std::ifstream input(argv[2]);
        require(input.good(), "cannot open combat catalog");
        const auto catalog = ew4::content::read_combat_catalog(input);
        std::vector<Path> scenarios;
        for (const auto& entry : std::filesystem::directory_iterator(assets)) {
            if (entry.is_regular_file() && entry.path().extension() == ".btl") scenarios.push_back(entry.path());
        }
        std::sort(scenarios.begin(), scenarios.end());
        require(scenarios.size() == 101, "expected 101 scenarios in the frozen original");
        std::map<int, std::size_t> maps;
        Totals totals;
        for (const auto& scenario : scenarios) {
            try { validate(scenario, assets, catalog, maps, totals); }
            catch (const std::exception& error) { throw std::runtime_error(scenario.filename().string() + ": " + error.what()); }
        }
        require(maps.size() == 2 && maps.count(1) && maps.count(2), "both original worlds must be exercised");
        require(totals.active && totals.ground && totals.units && totals.unit_only, "missing original objective coverage");
        std::cout << "scenarios=" << scenarios.size() << " europe=" << maps.at(1) << " america=" << maps.at(2)
                  << " world_cells=" << totals.cells << " playable_cells=" << totals.active << " ground_objectives=" << totals.ground
                  << " unit_objectives=" << totals.units << " unit_only=" << totals.unit_only << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
