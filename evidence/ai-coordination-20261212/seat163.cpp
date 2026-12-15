// Two synthetic generated-root changes plus one control. Stop before a second round.
#define main old_trace_entry
#include "parents52-capture.cpp"
#undef main
#define main old_fixture_entry
#include "fixture163.cpp"
#undef main

void exercise(int own, const CombatDefinitions &defs) {
    auto g = make_case(own, 80, 1, 6);
    // A player-held site outside the two formations. Stop before its turn.
    // The original two-AI search fixture has no living player for victory checks.
    CombatCountrySnapshot observer{1, false, 0.0f};
    observer.name = observer.army_country_name = "por";
    g.position.countries.emplace(2, observer);
    place_city(g, 2, 0, 0, 2, 2, 1);
    const auto start = g.battle.round;
    for (int i = 0; i < 100 && !g.battle.player_won && g.battle.round == start; ++i) {
        if (g.turn.current_country == 2)
            break;
        if (g.turn.prompt != TurnPrompt::none) {
            acknowledge_turn_prompt(g.position, defs, g.battle, g.turn, g.battle_random);
            continue;
        }
        const int seat = g.turn.current_country;
        expect(computer_turn(g.position, seat) && !g.ai.submitted, "seat");
        Record52 rec;
        JointDecisionTrace trace;
        decision_observer = &rec;
        auto step = runtime::advance_computer_play(g, defs, AiPolicy::enhanced, &trace);
        decision_observer = nullptr;
        std::cout << own << '\t' << seat << '\t' << i << '\t' << int(step.status) << '\t' << rec.review << '\t'
                  << rec.nodes << '\t' << trace.chosen_candidate_id << '\t' << rec.via << '\t' << rec.task << '\t'
                  << rec.target << '\t';
        auto &player = g.position.countries.at(seat);
        if (const auto pos = player.theater_directives.find(0); pos != player.theater_directives.end())
            std::cout << int(pos->second.mission) << '/' << pos->second.target;
        std::cout << '\t';
        if (g.ai.submitted) {
            const auto cmd = *g.ai.submitted;
            const auto actor = at(g.position, defs, cmd.source);
            const auto target = at(g.position, defs, cmd.target);
            const auto tick = runtime::advance_computer_play(g, defs, AiPolicy::enhanced);
            expect(tick.action && tick.action->command == cmd && accepted(*tick.action), "settlement");
            std::cout << int(cmd.kind) << ',' << actor.id << ',' << cmd.source << ',' << cmd.target << ','
                      << cmd.card;
            if (std::get_if<MovementResult>(&tick.action->action))
                expect(actor.id && actor.owner == seat && actor.id == at(g.position, defs, cmd.target).id, "arrival");
            if (const auto *hit = std::get_if<AttackResult>(&tick.action->action)) {
                expect(actor.owner == seat && actor.id && target.id && hit->damage_steps.size() >= 2, "attack");
                std::cout << ',' << std::min(actor.hp, hit->damage_steps[0].damage) << ','
                          << std::min(target.hp, hit->damage_steps[1].damage);
            }
        } else
            std::cout << '-';
        std::cout << '\t' << digest(random_state(g)) << '\n';
    }
    expect(!g.battle.player_won && g.turn.current_country == 2 && g.battle.round == start, "missing player");
}

int main() try {
    const auto defs = make_defs();
    for (int a : {235, 270, 290})
        exercise(a, defs);
    return 0;
} catch (const std::exception &ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
