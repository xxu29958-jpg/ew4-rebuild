// Compare complete activations at every authoritative boundary.
// Copies only. A pending save is actually decoded before settlement.
#define main unused_observer52
#include "parents52-capture.cpp"
#undef main

namespace {
void require239(bool ok, const char* what) {
    if (!ok) throw std::logic_error(what);
}

AiTickResult step239(runtime::GameState& game, const CombatDefinitions& d, bool instant) {
    return advance_ai_tick(game.position, d, game.battle, game.turn, game.headquarters, game.ai, game.bounds,
                           game.battle_random, game.platform_random, instant, AiPolicy::enhanced, &game.strategy_random);
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 3 || !SetThreadAffinityMask(GetCurrentThread(), 1)) return 2;
    const fs::path assets = argv[1], folder = argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d = content::read_combat_catalog(file).definitions;
    const auto cid = read_file_text(assets/"content-id.txt");
    std::string key, path, hash;
    int mode;
    while (std::cin >> key >> path >> hash >> mode) {
        const auto bytes = tools::read_file(folder/path);
        require239(sha(bytes) == hash && mode == 0, "input");
        const auto orig = persistence::decode_game_save(bytes, cid, d);
        const auto& queue = orig.state;
        const auto seat = queue.turn.current_country;
        const auto& initial = orig.state.position.countries.at(seat);
        const auto& prior = initial.sector_posture_prior;
        require239(!queue.ai.submitted && !queue.ai.followup && !queue.battle.player_won &&
                   computer_turn(queue.position, seat) && queue.turn.prompt == TurnPrompt::none &&
                   orig.format_version == 29 && CandidateDecision::built &&
                   candidate_theater_policy(queue.position, queue.battle, AiPolicy::enhanced), "authority");
        struct Record {
            std::vector<AiCommand> commands;
            runtime::GameState end;
            int ticks{}, pending{}, reads{}, closed{};
        };
        const auto follow = [&](bool instant) {
            Record track;
            auto game = orig.state, reference = orig.state;
            const auto cold = [&]() {
                const auto image = persistence::encode_game_save(game, orig.generation, d, orig.viewport);
                auto next = persistence::decode_game_save(image, cid, d);
                require239(next.format_version == 29 && next.state == game && next.viewport == orig.viewport &&
                           next.generation == orig.generation, "V29");
                game = std::move(next.state);
                ++track.reads;
            };
            auto settle = [&](auto& state) {
                return settle_ai_command(state.position, d, state.battle, state.turn, state.headquarters,
                                         state.ai, state.battle_random, state.platform_random, AiPolicy::enhanced);
            };
            auto compare = [&]() {
                require239(random_state(game) == random_state(reference) && game == reference, "resume");
                require239(track.closed || game.position.countries.at(seat).sector_posture_prior == prior, "early update");
            };
            while (!track.closed && !game.battle.player_won && game.turn.prompt == TurnPrompt::none) {
                require239(++track.ticks <= 1000 && game.turn.current_country == seat, "progress");
                const auto now = step239(game, d, instant);
                const auto ref = step239(reference, d, instant);
                track.closed += now.status == AiTickStatus::country_advanced;
                require239(now.status == ref.status, "clock");
                compare();
                if (now.status == AiTickStatus::submitted) {
                    require239(!instant && game.ai.submitted && !game.ai.submitted->instant, "staging");
                    const auto expected = *game.ai.submitted;
                    cold();
                    ++track.pending;
                    const auto done = settle(game);
                    const auto second = settle(reference);
                    require239(expected == done.command && expected == second.command && !game.ai.submitted, "commit");
                    compare();
                    track.commands.push_back(done.command);
                } else if (now.status == AiTickStatus::executed) {
                    require239(instant && now.action && now.action->command.instant && ref.action &&
                               now.action->command == ref.action->command, "immediate");
                    track.commands.push_back(now.action->command);
                    cold();
                }
            }
            cold();
            track.end = std::move(game);
            return track;
        };
        auto a = follow(false);
        auto b = follow(true);
        const auto& after = a.end.position.countries.at(seat);
        const auto& other = b.end.position.countries.at(seat);
        for (auto& c : b.commands) c.instant = false;
        int faces = 0;
        auto compared = b.end;
        compared.position.countries.at(seat).last_command_instant = after.last_command_instant;
        const bool same = compared == a.end;
        for (std::size_t n = 0; n < a.end.position.tiles.size(); ++n) {
            const auto& left = a.end.position.tiles[n].unit;
            auto& right = compared.position.tiles[n].unit;
            if (left && right && left->identity == right->identity && left->facing_positive != right->facing_positive) {
                ++faces;
                right->facing_positive = left->facing_positive;
            }
        }
        // Inter-mode differences are observations. Only the in-mode
        // comparisons above require full bitwise random stream identity.
        std::cout << key << '\t' << a.ticks << '\t' << b.ticks << '\t' << a.pending << '\t'
                  << b.commands.size() << '\t' << a.reads << '\t' << b.reads << '\t' << a.closed << '\t' << b.closed
                  << '\t' << (after.sector_posture_prior != prior) << '\t' << (other.sector_posture_prior != prior)
                  << '\t' << (a.commands == b.commands) << '\t' << (random_state(a.end) == random_state(b.end))
                  << '\t' << (after.sector_posture_prior == other.sector_posture_prior)
                  << '\t' << (after.observed_contacts == other.observed_contacts)
                  << '\t' << same << '\t' << faces << '\t' << (compared == a.end) << '\n' << std::flush;
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
