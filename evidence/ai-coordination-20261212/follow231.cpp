// Counterfactual at a round prompt. Other sides make no intervening
// moves. The full allowance is used only for a path query, never to
// submit a move. Each actual command trial has its own in-memory board.
#include "response230.hpp"
#include "rules/movement.hpp"

int main(int argc, char** argv) try {
    static_assert(CandidateDecision::built);
    if (argc != 3) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto content = text(assets / "content-id.txt");
    std::string key, file;
    int seat, count;
    std::uint64_t uid;
    std::cout << "key\tuid\tsrc\tcost\tage\treset\tfull\ttile\tseen\toccupant\tnormal\tupper\tmove\ttarget\tlegal\n";
    while (std::cin >> key >> file >> seat >> uid >> count) {
        const auto bytes = tools::read_file(fs::path(argv[2]) / file);
        const auto saved = persistence::decode_game_save(bytes, content, defs);
        auto g = saved.state;
        auto& b = g.position;
        check(saved.format_version == 29 && g.turn.prompt == TurnPrompt::round_notice && !g.ai.submitted &&
              !g.ai.followup && !g.battle.player_won && count > 0 && !b.countries.at(seat).turn_started);
        CandidateDecision scope(seat, true);
        begin_country_turn(b, defs, seat, g.battle.round);
        const int start = tile_of(b, uid);
        check(start >= 0 && commands_unit(b, seat, start));
        const auto& u = b.tiles[start].unit.value();
        const auto mask = compute_theater_visibility(b, defs, seat);
        const int full = supplied_movement(u, defs);
        const auto available = [&](int budget) {
            const auto range = query_movement(b, defs, start,
                {seat, true, budget, mask, MovementVisibilityMode::restrict_to_visible});
            check(!range.capacity_reached);
            return range.destinations;
        };
        const auto current = available(-1), relaxed = available(full);
        for (int j = 0; j < count; ++j) {
            int land, aim;
            check(bool(std::cin >> land >> aim));
            const bool seen = is_tile_directly_visible(b, mask, land);
            const bool normal = std::ranges::find(current, land) != current.end();
            const bool possible = std::ranges::find(relaxed, land) != relaxed.end();
            int status = -1, legal = -1;
            if (normal) {
                auto trial = g;
                status = validate(trial, defs, seat, {start, land, -1, uid}, 0);
                check(status == 0 && tile_of(trial.position, uid) == land);
                const auto sight = compute_theater_visibility(trial.position, defs, seat);
                const auto targets = attack_targets(trial.position, defs, land, sight);
                legal = std::ranges::find(targets, aim) != targets.end();
            }
            const auto& site = b.tiles.at(land);
            std::cout << key << '\t' << uid << '\t' << start << '\t' << u.supply_cost << '\t'
                      << u.turns_isolated << '\t' << u.movement << '\t' << full << '\t' << land << '\t'
                      << seen << '\t' << (seen && site.unit ? site.unit->identity : 0) << '\t'
                      << normal << '\t' << possible << '\t' << status << '\t' << aim << '\t' << legal << '\n';
        }
        check(persistence::encode_game_save(saved.state, saved.generation, defs, saved.viewport) == bytes);
    }
    return std::cin.eof() && std::cout ? 0 : 3;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
