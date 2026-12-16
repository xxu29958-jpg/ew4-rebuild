// Conditional only. Use saved handover snapshots, but neither play a
// player's turn nor predict its choices. Only the named side receives
// its ordinary start. No client commands or saves are written.
#include "response230.hpp"

int main(int argc, char** argv) try {
    static_assert(CandidateDecision::built);
    if (argc != 3) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto content = text(assets / "content-id.txt");
    std::string key, file;
    int side, count, home;
    std::uint64_t focus;
    std::cout << "key\tside\tuid\tsite\tcost\tage\thp\tround\tindex\tactor\tstart\tland\tgoal\tstatus"
                 "\tbefore\tremaining\tactor0\tactor1\tmovement\n";
    while (std::cin >> key >> file >> home >> focus >> side >> count) {
        const auto bytes = tools::read_file(fs::path(argv[2]) / file);
        const auto saved = persistence::decode_game_save(bytes, content, defs);
        auto g = saved.state;
        check(saved.format_version == 29 && g.turn.prompt == TurnPrompt::round_notice && !g.ai.submitted &&
              !g.ai.followup && !g.battle.player_won && count >= 0 && count <= 12);
        auto& b = g.position;
        const int place = tile_of(b, focus);
        check(place >= 0 && b.tiles[place].force_country() == home);
        const int cost = b.tiles[place].unit->supply_cost;
        const int age = b.tiles[place].unit->turns_isolated;
        const int start = hp(b, focus);
        CandidateDecision scope(side, true);
        if (count) {
            check(!b.countries.at(side).turn_started && side != home);
            begin_country_turn(b, defs, side, g.battle.round);
        }
        bool alive = true;
        for (int i = 0; i < std::max(1, count); ++i) {
            Step cmd{-1,-1,-1,0};
            if (count) check(bool(std::cin >> cmd.id >> cmd.origin >> cmd.landing >> cmd.target));
            const int before = hp(b, focus), actor = hp(b, cmd.id);
            const int movement = count && b.tiles[cmd.origin].unit ? b.tiles[cmd.origin].unit->movement : -1;
            const int status = !count ? -1 : !alive ? -2 : validate(g, defs, side, cmd, focus);
            std::cout << key << '\t' << side << '\t' << focus << '\t' << place << '\t' << cost << '\t'
                      << age << '\t' << start << '\t' << g.battle.round << '\t' << i << '\t' << cmd.id
                      << '\t' << cmd.origin << '\t' << cmd.landing << '\t' << cmd.target << '\t' << status
                      << '\t' << before << '\t' << hp(b, focus) << '\t' << actor << '\t' << hp(b, cmd.id)
                      << '\t' << movement << '\n';
            alive = status == 0;
        }
        check(persistence::encode_game_save(saved.state, saved.generation, defs, saved.viewport) == bytes);
    }
    return std::cin.eof() && std::cout ? 0 : 3;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
