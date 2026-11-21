#include "content/combat_position.hpp"
#include "file_bytes.hpp"
#include "rules/ai_production.hpp"
#include "rules/country_turn.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    try {
        if (argc != 4) throw std::invalid_argument("Expected staged assets, scenario filename and platform seed");
        using namespace ew4;
        const std::filesystem::path assets(argv[1]);
        std::ifstream input(assets / "combat-catalog.txt");
        const auto catalog = content::read_combat_catalog(input);
        const auto battle = reference::read_battle_data(tools::read_file(assets / argv[2]), reference::PayloadKind::scenario);
        const auto& header = battle.header;
        const auto map = assets / reference::classic_world_map_filename(header.map_id());
        const auto initial = content::initialize_combat_snapshot(battle, reference::read_world_map(tools::read_file(map)), catalog);
        const rules::AiSearchBounds bounds{header.origin_x(), header.origin_y(),
            header.origin_x() + header.width(), header.origin_y() + header.height()};
        rules::PlatformRandom random(static_cast<std::uint32_t>(std::stoul(argv[3])));
        std::chrono::steady_clock::duration elapsed{};
        std::size_t sources = 0, candidates = 0;
        for (const auto& [country_id, initial_country] : initial.countries) {
            if (initial_country.relationship_group < 1 || initial_country.relationship_group > 3) continue;
            auto position = initial;
            rules::begin_country_turn(position, catalog.definitions, country_id, 1);
            const auto context = rules::ai_strategy_context(catalog.definitions,
                rules::ai_production_availability(position, catalog.definitions, country_id));
            for (int source : position.countries.at(country_id).territory_order) {
                const auto& unit = position.tiles.at(source).unit;
                if (!unit || unit->movement <= 0 || unit->morale == -3 || unit->behavior < 0 || unit->behavior > 2) continue;
                const auto start = std::chrono::steady_clock::now();
                const auto choices = rules::query_ai_strategic_candidates(position, catalog.definitions, country_id,
                    source, bounds, context, random);
                elapsed += std::chrono::steady_clock::now() - start;
                ++sources;
                candidates += choices.size();
                std::cout << "UNIT " << country_id << ' ' << source;
                for (const auto& choice : choices) std::cout << " C " << choice.first << ' ' << choice.second << ' ' << choice.score;
                std::cout << " RNG " << random.state().rear;
                for (auto word : random.state().words) std::cout << ' ' << word;
                std::cout << '\n';
            }
        }
        if (sources == 0 || candidates == 0 || !std::cout) throw std::runtime_error("Empty or incomplete strategic workload");
        std::cerr << sources << ' ' << candidates << ' '
                  << std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
