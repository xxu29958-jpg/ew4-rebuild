// Standalone diagnostic. Link the candidate libraries, no client or turn loop.
// Args: asset_root (save_path host tile visitor unit_id visible_stop_count)+.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/card_action.hpp"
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
void refresh(runtime::GameState& game, const CombatDefinitions& defs, int seat, int source) {
    auto& b = game.position;
    check(commands_unit(b, seat, source), "command denied");
    begin_unit_turn(b.tiles.at(source).unit.value(), defs, b.countries.at(seat), game.battle.round);
}
MovementResult move(runtime::GameState& game, const CombatDefinitions& defs, int seat, int source, int dest,
                    std::span<const std::uint8_t> visibility) {
    return execute_movement(game.position, defs, seat, source, dest, game.battle, game.battle_random,
                            game.platform_random, false, &game.headquarters, visibility);
}

// Only a diagnostic observer sees all adjacent units. Never pass its list to either planner.
// Each attacker receives its own independent board, permission check, refresh and view.
std::string capture_options(const runtime::GameState& after, const CombatDefinitions& defs, int host, int site,
                            int card) {
    const auto& board = after.position;
    std::string result;
    for (int src : board.grid.neighbors(site)) {
        if (src < 0) continue;
        const auto& tile = board.tiles.at(src);
        const int seat = tile.force_country().value_or(-1);
        if (!tile.active || !tile.unit || seat < 0 || !countries_hostile(board, host, seat) ||
            !commands_unit(board, seat, src)) continue;
        CandidateDecision scope(seat, board.countries.at(seat).ai_controlled);
        auto test = after;
        refresh(test, defs, seat, src);
        const auto vis = compute_theater_visibility(test.position, defs, seat);
        if (!is_tile_directly_visible(test.position, vis, site)) continue;
        const auto arrival = move(test, defs, seat, src, site, vis);
        if (arrival.status != MovementStatus::applied || test.position.tiles.at(site).country != seat) continue;
        check(!can_play_card(test.position, defs, host, card, site), "former host still eligible");
        if (!result.empty()) result += ',';
        result += std::to_string(seat) + "@" + std::to_string(src);
    }
    return result.empty() ? "-" : result;
}

void inspect(const CombatDefinitions& defs, const std::string& content_id, const fs::path& file,
             int host, int site, int guest, std::uint64_t uid, int expected) {
    const auto bytes = tools::read_file(file);
    const auto saved = persistence::decode_game_save(bytes, content_id, defs);
    const auto& original = saved.state;
    const auto name = file.parent_path().filename().string();
    check(saved.format_version == 29 && original.battle.round == 1000 && original.battle.round_limit == 999 &&
          original.battle.player_won == false && original.battle.entry_mode == ConquestEntryMode::global_conquest,
          "expected V29 global limit save");
    // Do not simulate a new turn. Lift only the terminal gate on a shared in-memory baseline.
    auto control = original;
    control.battle.round_limit = control.battle.round;
    control.battle.player_won.reset();
    auto& b = control.position;
    check(!refresh_battle_result(b, control.battle) && !control.battle.player_won.has_value(), "still terminal");
    const auto& origin = b.tiles.at(site);
    check(b.dynamic_battlefield && b.city_industry && b.countries.at(host).ai_controlled &&
          b.countries.at(guest).ai_controlled && formation_tiles(b, host).empty() &&
          origin.unit && origin.unit->identity == uid && origin.guest_country == guest && origin.country == host &&
          countries_can_pass(b, guest, host) && commands_site(b, host, site) && !commands_unit(b, host, site),
          "seat or command scope");
    CandidateDecision visitor(guest, true);
    refresh(control, defs, guest, site);
    const auto vis = compute_theater_visibility(b, defs, guest);
    const bool threat = city_entry_threatened(b, defs, site, vis);
    const bool guard = reserve_ai_garrison(b, defs, site, true, vis);
    const auto search = query_movement(b, defs, site, {guest, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
    check(!search.capacity_reached && static_cast<int>(search.destinations.size()) == expected, "stop count changed");
    {
        CandidateDecision owner(host, true);
        check(!recover_field_army(b, defs, control.battle, host, control.bounds), "recovery without vacancy");
    }
    int count = 0;
    for (int dest : search.destinations) {
        auto after = control;
        const auto travel = move(after, defs, guest, site, dest, vis);
        auto& board = after.position;
        std::cout << name << '\t' << host << '\t' << site << '\t' << guest << '\t' << uid << '\t' << threat
                  << '\t' << guard << '\t' << dest << '\t' << static_cast<int>(travel.status) << '\t'
                  << travel.territory_changes.size() << '\t' << travel.battle_ended;
        if (travel.status != MovementStatus::applied || travel.battle_ended) {
            std::cout << "\t-\t-\t-\t-\t-\t-\n";
            continue;
        }
        const auto& spot = board.tiles.at(site);
        const auto& moved = board.tiles.at(dest);
        check(!after.battle.player_won.has_value() && !spot.unit && !spot.guest_country && spot.country == host &&
              moved.unit && moved.unit->identity == uid && moved.force_country() == guest, "vacancy or identity");
        CandidateDecision owner(host, true);
        const auto plan = recover_field_army(board, defs, after.battle, host, after.bounds);
        check(plan && plan->kind == AiPlanKind::card && plan->intermediate == site, "no same-site plan");
        const int card = plan->card;
        check(defs.cards.at(card).kind == CardKind::recruit && can_play_card(board, defs, host, card, site),
              "plan not eligible");
        auto occupied = b;
        check(!can_play_card(occupied, defs, host, card, site) &&
              !execute_card_purchase(occupied, defs, host, card, site).purchased &&
              occupied.countries.at(host).resources == b.countries.at(host).resources &&
              occupied.tiles.at(site).unit->identity == uid, "control purchase");
        const auto rivals = capture_options(after, defs, host, site, card);
        const auto cost = card_cost(defs, card, &spot);
        const auto before = board.countries.at(host).resources;
        const auto guest_before = board.countries.at(guest).resources;
        const int sector = card_sector(board, card, site);
        const auto funds = sector_funds(board, host, sector);
        const auto next_id = board.next_unit_identity;
        const auto settled = execute_card_purchase(board, defs, host, card, site);
        const auto& final = board.tiles.at(site);
        check(settled.purchased && settled.recruited && settled.cost == cost &&
              board.countries.at(host).resources == balance_after_card(before, card, cost) &&
              sector_funds(board, host, sector) == balance_after_card(funds, card, cost) &&
              board.countries.at(guest).resources == guest_before, "charge");
        check(final.unit && final.unit->identity == next_id && next_id != uid && final.country == host &&
              !final.guest_country && commands_unit(board, host, site) && !commands_unit(board, guest, site) &&
              board.tiles.at(dest).unit->identity == uid && !can_play_card(board, defs, host, card, site),
              "ownership or duplicate purchase");
        std::cout << '\t' << card << '\t' << cost.money << '\t' << cost.industry << '\t' << cost.food
                  << '\t' << next_id << '\t' << rivals << '\n';
        ++count;
    }
    check(persistence::encode_game_save(original, saved.generation, defs, saved.viewport) == bytes,
          "original snapshot drift");
    std::cerr << name << " site=" << site << " completed=" << count << "/" << expected << '\n';
}
} // namespace

int main(int argc, char** argv) try {
    check(argc >= 8 && (argc-2) % 6 == 0, "expected asset root and six fields per site");
    const fs::path root = argv[1];
    std::istringstream catalog(read_text(root / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto id = read_text(root / "content-id.txt");
    std::cout << "game\thost\tsite\tguest\tvisitor_id\tthreat\tguard\tstop\tmove_status\tterritory_changes"
                 "\tended\tcard\tmoney\tindustry\tfood\thost_unit_id\tcaptors_seat_at_source\n";
    for (int i = 2; i < argc; i += 6)
        inspect(defs, id, argv[i], std::stoi(argv[i+1]), std::stoi(argv[i+2]), std::stoi(argv[i+3]),
                std::stoull(argv[i+4]), std::stoi(argv[i+5]));
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
