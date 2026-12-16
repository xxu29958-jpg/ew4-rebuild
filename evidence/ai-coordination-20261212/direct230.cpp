// Compare one legal action followed by immediate settlement. This is a
// condition, not a new policy. No other orders, purchases or future turns.
#include "response230.hpp"
int main(int argc, char** argv) try {
    static_assert(CandidateDecision::built);
    if (argc != 3) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto content = text(assets / "content-id.txt");
    std::string key, file;
    int seat, objective;
    Step cmd{};
    std::cout << "key\tuid\tfrom\tcost0\tage0\tbase\tfrozen\tplace\tdistance\tbefore\tlanded"
                 "\towner\ttransport\tcost\tage\treset\thp\tgoal\tother0\tother1\n";
    while (std::cin >> key >> file >> seat >> objective >> cmd.id >> cmd.origin >> cmd.landing >> cmd.target) {
        const auto bytes = tools::read_file(fs::path(argv[2]) / file);
        const auto saved = persistence::decode_game_save(bytes, content, defs);
        auto g = saved.state;
        auto& b = g.position;
        check(saved.format_version == 29 && g.turn.current_country == seat &&
              g.turn.prompt == TurnPrompt::none && !g.ai.submitted && !g.ai.followup &&
              !g.battle.player_won && b.countries.at(seat).turn_started && b.city_industry);
        CandidateDecision scope(seat, true);
        const auto prior = b.tiles.at(cmd.origin).unit.value();
        check(prior.identity == cmd.id && b.tiles.at(cmd.origin).force_country() == seat);
        const auto other = cmd.target < 0 ? 0 : b.tiles.at(cmd.target).unit.value().identity;
        check(!validate(g, defs, seat, cmd, other));
        const auto landed = hp(b, cmd.id);
        const auto defender = other ? hp(b, other) : -1;
        finish_country_turn(b, defs, seat, g.battle_random);
        const int place = tile_of(b, cmd.id);
        check(place == cmd.landing);
        const auto& u = b.tiles.at(place).unit.value();
        std::cout << key << '\t' << cmd.id << '\t' << cmd.origin << '\t' << prior.supply_cost << '\t'
                  << prior.turns_isolated << '\t' << supplied_movement(prior, defs) << '\t'
                  << refreshed_movement(prior, defs) << '\t' << place << '\t'
                  << b.grid.distance(place, objective) << '\t' << prior.strength << '\t' << landed
                  << '\t' << b.tiles[place].country.value_or(-1) << '\t' << u.transported << '\t'
                  << u.supply_cost << '\t' << u.turns_isolated << '\t' << refreshed_movement(u, defs)
                  << '\t' << u.strength << '\t' << b.tiles.at(objective).country.value_or(-1)
                  << '\t' << (other ? hp(saved.state.position, other) : -1) << '\t' << defender << '\n';
        check(persistence::encode_game_save(saved.state, saved.generation, defs, saved.viewport) == bytes);
    }
    return std::cin.eof() && std::cout ? 0 : 3;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
