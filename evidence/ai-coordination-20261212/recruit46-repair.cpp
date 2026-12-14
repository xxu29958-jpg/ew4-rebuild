// End-position-only audit for the two facilities below the durability threshold.
// The repair and each opponent's legal response use independent copies. No turn loop.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/unit_turn.hpp"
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

int legal(const CombatSnapshot& board, const CombatDefinitions& defs, int host, int site) {
    int total = 0;
    for (const auto& [id, card] : defs.cards)
        if (card.kind == CardKind::recruit && can_play_card(board, defs, host, id, site)) ++total;
    return total;
}

void replies(const std::string& game, const runtime::GameState& base, const CombatDefinitions& defs,
             int host, int site, bool occupied) {
    const auto& b = base.position;
    for (int src : b.grid.neighbors(site)) {
        if (src < 0) continue;
        const auto& tile = b.tiles.at(src);
        if (!tile.unit || !tile.force_country()) continue;
        const int owner = *tile.force_country();
        if (!countries_hostile(b, host, owner)) continue;
        auto copy = base;
        auto& board = copy.position;
        const auto& n = board.countries.at(owner);
        const auto& actor = *tile.unit;
        board.delegated_turn = !n.ai_controlled && board.player_sector >= 0 &&
                               board.player_sector != actor.command_sector;
        const CandidateDecision scope(owner, n.ai_controlled || board.delegated_turn);
        check(commands_unit(board, owner, src), "reply authority");
        begin_unit_turn(*board.tiles.at(src).unit, defs, n, copy.battle.round);
        const auto vis = compute_theater_visibility(board, defs, owner);
        const bool seen = is_tile_directly_visible(board, vis, site);
        bool offered = false, applied = false;
        const int before = occupied ? board.tiles.at(site).unit->strength : 0;
        if (seen && occupied) {
            const auto targets = attack_targets(board, defs, src, vis);
            offered = std::ranges::find(targets, site) != targets.end();
            if (offered) {
                const auto hit = execute_attack(board, defs, {owner, src, site, false, false}, copy.battle,
                                                copy.headquarters, copy.battle_random, copy.platform_random);
                applied = hit.status == AttackStatus::applied;
            }
        } else if (seen) {
            const auto options = query_movement(board, defs, src,
                {owner, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
            offered = std::ranges::find(options.destinations, site) != options.destinations.end();
            if (offered) {
                const auto move = execute_movement(board, defs, owner, src, site, copy.battle, copy.battle_random,
                                                   copy.platform_random, false, &copy.headquarters, vis);
                applied = move.status == MovementStatus::applied && board.tiles.at(site).country == owner;
            }
        }
        const auto& after = board.tiles.at(site);
        const int loss = occupied ? before - (after.unit ? after.unit->strength : 0) : 0;
        std::cerr << game << '\t' << site << '\t' << occupied << '\t' << owner << '\t' << src
                  << '\t' << (tile.terrain_id == 1) << '\t' << actor.identity << '\t' << seen
                  << '\t' << offered << '\t' << applied << '\t' << before << '\t' << loss << '\n';
    }
}

void inspect(const CombatDefinitions& defs, const std::string& id, const fs::path& file, int site) {
    const auto bytes = tools::read_file(file);
    const auto saved = persistence::decode_game_save(bytes, id, defs);
    const auto& original = saved.state;
    const auto name = file.parent_path().filename().string();
    check(saved.format_version == 29 && original.battle.round == 1000 && original.battle.round_limit == 999 &&
          original.battle.player_won == false && original.battle.entry_mode == ConquestEntryMode::global_conquest,
          "input identity");
    auto control = original;
    control.battle.player_won.reset();
    control.battle.round_limit = original.battle.round;
    auto& b = control.position;
    check(!refresh_battle_result(b, control.battle), "terminal copy");
    const auto& cell = b.tiles.at(site);
    const auto& building = *cell.construction;
    const int host = cell.country.value();
    const auto& n = b.countries.at(host);
    const int sector = site_sector(b, site);
    b.delegated_turn = !n.ai_controlled && b.player_sector >= 0 && sector != b.player_sector;
    check((n.ai_controlled || b.delegated_turn) && commands_site(b, host, site) &&
          formation_tiles(b, host).empty() && building.durability < 30, "scope or condition");
    const CandidateDecision scope(host, true);
    const auto vis = compute_theater_visibility(b, defs, host);
    const auto proposal = plan_ai_repair(b, defs, host, control.bounds, vis);
    const auto available = sector_funds(b, host, sector);
    const auto cost = repair_construction_cost(building);
    const bool permitted = can_repair_construction(b, host, site);
    const auto before = recover_field_army(b, defs, control.battle, host, control.bounds, vis);
    auto fixed = control;
    auto& board = fixed.position;
    const bool applied = execute_repair_construction(board, host, site);
    check(applied == permitted, "repair query and execution differ");
    const auto& after = *board.tiles.at(site).construction;
    const auto left = sector_funds(board, host, sector);
    const auto& funds = board.countries.at(host).resources;
    if (applied) {
        check(available.money - left.money == cost.money && available.industry - left.industry == cost.industry &&
              n.resources.money - funds.money == cost.money && n.resources.industry - funds.industry == cost.industry &&
              after.durability == building.durability + 35 && after.population == building.population && after.used &&
              !can_repair_construction(board, host, site), "repair settlement");
    }
    const auto plan = recover_field_army(board, defs, fixed.battle, host, fixed.bounds);
    std::cout << name << '\t' << site << '\t' << host << '\t' << b.delegated_turn << '\t'
              << cell.guest_country.value_or(-1) << '\t' << building.population << '\t' << building.durability
              << '\t' << available.money << '\t' << available.industry << '\t' << legal(b, defs, host, site)
              << '\t' << (before ? before->intermediate : -1) << '\t' << (proposal ? proposal->intermediate : -1)
              << '\t' << permitted << '\t' << applied << '\t' << after.durability << '\t'
              << available.money - left.money << '\t' << available.industry - left.industry << '\t'
              << legal(board, defs, host, site) << '\t' << (plan ? plan->intermediate : -1);
    if (applied && plan && plan->intermediate == site && !cell.unit) {
        auto trial = fixed;
        auto& state = trial.position;
        const auto buy = execute_card_purchase(state, defs, host, plan->card, site);
        const auto& unit = state.tiles.at(site).unit;
        const auto final_funds = sector_funds(state, host, sector);
        check(buy.purchased && buy.recruited && unit && unit->identity == board.next_unit_identity &&
              left.money - final_funds.money == buy.cost.money && left.industry - final_funds.industry == buy.cost.industry &&
              commands_unit(state, host, site) && !can_play_card(state, defs, host, plan->card, site),
              "same-site recruitment");
        std::cout << '\t' << plan->card << '\t' << buy.cost.money << '\t' << buy.cost.industry
                  << '\t' << unit->strength << '\t' << unit->movement << '\t' << unit->attack_blocked << '\n';
        replies(name, control, defs, host, site, false);
        replies(name, trial, defs, host, site, true);
    } else {
        std::cout << "\t-\t-\t-\t-\t-\t-\n";
    }
    check(persistence::encode_game_save(original, saved.generation, defs, saved.viewport) == bytes,
          "original drift");
}
}

int main(int argc, char** argv) try {
    check(argc > 2 && (argc-2) % 2 == 0, "assets and pairs of end save and tile");
    const fs::path root = argv[1];
    std::istringstream catalog(read_text(root / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto id = read_text(root / "content-id.txt");
    std::cout << "game\ttile\thost\tdelegated\tguest\tpop\tdurability\tbudget_money\tbudget_industry\tcards"
                 "\trecovery_target\trepair_proposal\tlegal_repair\tpaid_repair\tdurability_after"
                 "\trepair_money\trepair_industry\tcards_after\trecovery_after\tcard\tmoney\tindustry"
                 "\tstrength\tmove\tblocked\n";
    std::cerr << "game\ttile\toccupied\tcountry\tsource\twater\tunit\tvisible\toffered\tapplied\tbefore\tloss\n";
    for (int i = 2; i < argc; i += 2) inspect(defs, id, argv[i], std::stoi(argv[i + 1]));
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
