// Additional conditions only. No orders, turn transition or saved output.
// Args: asset root followed by (save path, site, risk|pressure|food).
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/theater_belief.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {
void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

std::string read_text(const fs::path& file) {
    const auto data = tools::read_file(file);
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}

void inspect(const CombatDefinitions& defs, const std::string& id, const fs::path& path, int site,
             const std::string& action) {
    const auto bytes = tools::read_file(path);
    const auto saved = persistence::decode_game_save(bytes, id, defs);
    const auto& state = saved.state;
    check(saved.format_version == 29 && state.battle.round == 1000 && state.battle.round_limit == 999 &&
          state.battle.player_won == false && state.battle.entry_mode == ConquestEntryMode::global_conquest,
          "unrecognized source");
    auto b = state.position;
    auto& tile = b.tiles.at(site);
    const int host = tile.country.value();
    auto& n = b.countries.at(host);
    const auto game = path.parent_path().filename().string();
    auto emit = [&](const char* metric, auto value) {
        std::cout << game << '\t' << site << '\t' << action << '\t' << metric << '\t' << value << '\n';
    };
    check(formation_tiles(b, host).empty() && tile.construction, "outside cohort");
    if (action == "risk") {
        int in_scope = 0, out_of_scope = 0;
        for (int src : b.grid.neighbors(site)) {
            if (src < 0) continue;
            const auto& cell = b.tiles.at(src);
            const auto owner = cell.force_country();
            if (!cell.active || !cell.unit || !owner || !countries_hostile(b, host, *owner)) continue;
            if (commands_unit(b, *owner, src)) ++in_scope;
            else ++out_of_scope;
        }
        emit("in_scope", in_scope);
        emit("out_of_scope", out_of_scope);
        return;
    }
    b.delegated_turn = !n.ai_controlled && b.player_sector >= 0 && site_sector(b, site) != b.player_sector;
    check(commands_site(b, host, site), "facility scope");
    CandidateDecision scope(host, n.ai_controlled || b.delegated_turn);
    if (action == "pressure") {
        check(tile.construction->durability < 30, "not a broken facility");
        const auto vis = compute_theater_visibility(b, defs, host);
        int friendly = 0, hostile = 0;
        for (int x = 0; x < static_cast<int>(b.tiles.size()); ++x) {
            const auto& cell = b.tiles.at(x);
            const auto owner = cell.force_country();
            if (!cell.unit || !owner || b.grid.distance(site, x) > 2 || !is_tile_directly_visible(b, vis, x)) continue;
            if (*owner == host || countries_allied(b, host, *owner)) friendly += cell.unit->strength;
            else if (countries_hostile(b, host, *owner)) hostile += cell.unit->strength;
        }
        emit("visible_friendly", friendly);
        emit("visible_hostile", hostile);
        return;
    }
    check(action == "food" && tile.guest_country && !commands_unit(b, host, site), "food diagnostic scope");
    tile.unit.reset();
    set_guest_country(b, site, std::nullopt);
    tile.construction->population = 270;
    int lowest = -1, choices = 0;
    for (const auto& [key, card] : defs.cards) {
        if (card.kind != CardKind::recruit || !can_play_card(b, defs, host, key, site)) continue;
        const auto profile = find_army(defs, n.army_country_name, card.army_type, card.grade);
        check(profile != nullptr, "unresolved unit");
        const int consumption = defs.armies.at(profile->definition_index).consumption;
        lowest = lowest < 0 ? consumption : std::min(lowest, consumption);
        ++choices;
    }
    const int income = country_income(b, defs, host).food;
    emit("food", n.resources.food);
    emit("country_income_food", income);
    emit("choices", choices);
    emit("least_consumption", lowest);
    check(lowest > n.resources.food + income, "no food gap");
    for (int deficit : {1, 0}) {
        n.resources.food = lowest - income - deficit;
        const auto suggestion = recover_field_army(b, defs, state.battle, host, state.bounds);
        emit(deficit ? "one_short_target" : "enough_target", suggestion ? suggestion->intermediate : -1);
    }
}
}

int main(int argc, char** argv) try {
    check(argc > 2 && (argc-2) % 3 == 0, "expected save, tile and action");
    const fs::path assets = argv[1];
    std::istringstream input(read_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(input).definitions;
    const auto id = read_text(assets / "content-id.txt");
    std::cout << "game\tsite\taction\tmetric\tvalue\n";
    for (int i = 2; i < argc; i += 3)
        inspect(defs, id, argv[i], std::stoi(argv[i+1]), argv[i+2]);
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
