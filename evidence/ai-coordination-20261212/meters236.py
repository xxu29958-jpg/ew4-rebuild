"""Make a passive invoice for resume-world. Same generated files in every arm.
It logs pre/post debits, actual masks at review, scalar counters and search nodes.
No planning call, replay, user command or random draw is added.
"""
from hashlib import sha256
from pathlib import Path
import sys

source, out = map(Path, sys.argv[1:])
out.mkdir(exist_ok=False)


def read(name, digest):
    text = (source/name).read_text(encoding="utf8")
    if sha256(text.encode()).hexdigest() != digest:
        raise ValueError(name)
    return text


def edit(t, old, new):
    if t.count(old) != 1:
        raise ValueError(old)
    return t.replace(old, new)


play = read("tools/playthrough.cpp", "10505917d55b5679a7a56b4e3902c1c7b6c8e7c73ba601a19574d89226e687e1")
tick = read("src/rules/ai_execution.cpp", "bb23d2be73d877bed90d60451f3ce4cfc2da9fc5fe1336fe20a46b455c784a80")
tick = edit(tick, "                if (decision_observer) decision_observer->national_review(trace,position);",
r'''                note_operator(cursor.current_country, "meter_bits", definitions.ai_ablation.operator_trial.effective(cursor.current_country));
                note_operator(cursor.current_country, "meter_nodes", trace.nodes_evaluated);
                if (decision_observer) decision_observer->national_review(trace,position);''')

play = '#include "rules/decision_observer.hpp"\n#include "rules/card_action.hpp"\n#include "rules/country_turn.hpp"\n'+play
play = edit(play, "void play_duel(runtime::GameState game,", r'''
static_assert(CandidateDecision::built);
int measured_step = 0;
std::map<std::pair<int,std::string_view>, std::pair<std::int64_t,std::int64_t>> replacement_work;
void log_work(int seat, std::string_view label, std::int64_t value) {
    if (label.starts_with("replacement_")) {
        auto& t = replacement_work[{seat,label}];
        t.first += 1;
        t.second += value;
    } else if (label.starts_with("meter_")) {
        std::cerr<<"N\t"<<measured_step<<'\t'<<seat<<'\t'<<label<<'\t'<<value<<'\n';
        if (label=="meter_nodes") require(value>=0 && value<=96, "node limit");
        if (label=="meter_bits") require(value==3, "inactive operators");
    }
}
struct Debits {
    ResourceAmounts start;
    int actor, upkeep, flow, prior_cap, step, round;
    bool advisor, delegated;
    Debits(const runtime::GameState& g, const CombatDefinitions& d, int step_, bool human)
        : start(g.position.countries.at(g.turn.current_country).resources), actor(g.turn.current_country),
          upkeep(country_food_consumption(g.position,d,actor)), flow(country_income(g.position,d,actor).food),
          prior_cap(ai_food_markets(g.position,actor).import_capacity()), step(step_), round(g.battle.round),
          advisor(human), delegated(g.position.delegated_turn) {}
    void log(const runtime::GameState& g, const CombatDefinitions& d, bool trade, int target, int card) const {
        const auto& owner = g.position.countries.at(actor);
        const auto& after = owner.resources;
        const auto& cell = g.position.tiles.at(target);
        const bool hire = !trade && d.cards.at(card).kind==CardKind::recruit;
        const int use=country_food_consumption(g.position,d,actor);
        std::cerr<<"D\t"<<step<<'\t'<<round<<'\t'<<actor<<'\t'<<advisor<<'\t'<<delegated<<'\t'<<trade
                 <<'\t'<<hire<<'\t'<<target<<'\t'<<card<<'\t'<<site_sector(g.position,target)
                 <<'\t'<<start.money<<'\t'<<after.money<<'\t'<<start.industry<<'\t'<<after.industry
                 <<'\t'<<start.food<<'\t'<<after.food<<'\t'<<flow<<'\t'<<upkeep<<'\t'<<use<<'\t'<<prior_cap
                 <<'\t'<<(hire && cell.unit ? cell.unit->identity : 0)<<'\t'<<owner.morale_pressure<<'\n';
    }
};
void play_duel(runtime::GameState game,''')
play = edit(play, "    const int friendly_group = human->second.relationship_group;", r'''    operator_counter = &log_work;
    const int friendly_group = human->second.relationship_group;''')
play = edit(play, "        const auto next_identity = game.position.next_unit_identity;",
r'''        measured_step = steps;
        std::optional<Debits> pricing;
        if (game.ai.submitted && (game.ai.submitted->kind == AiCommandKind::trade ||
                                  game.ai.submitted->kind == AiCommandKind::card))
            pricing.emplace(game, catalog.definitions, steps, false);
        const auto next_identity = game.position.next_unit_identity;''')
play = edit(play, "                    const auto& c = tick.action->command;", r'''                    const auto& c = tick.action->command;
                    if (pricing) {
                        if (c.kind==AiCommandKind::trade) require(std::get<SupplyResult>(tick.action->action).accepted, "trade");
                        else require(std::get<CardPurchaseResult>(tick.action->action).purchased, "card");
                        pricing->log(game, catalog.definitions, c.kind==AiCommandKind::trade, c.target, c.card);
                    }''')
play = edit(play, "            apply(game, catalog.definitions, action, record ? &*record : nullptr, steps);",
r'''            if (action.kind=="trade" || action.kind=="card") pricing.emplace(game, catalog.definitions, steps, true);
            apply(game, catalog.definitions, action, record ? &*record : nullptr, steps);
            if (pricing) pricing->log(game, catalog.definitions, action.kind=="trade",action.target,action.card);''')
play = edit(play, "        record->complete(steps, &game, &catalog.definitions);", r'''        record->complete(steps, &game, &catalog.definitions);
        operator_counter = nullptr;
        for (auto& [key, value] : replacement_work)
            std::cerr<<"W\t"<<key.first<<'\t'<<key.second<<'\t'<<value.first<<'\t'<<value.second<<'\n';''')
for name, t in [("play.cpp", play), ("tick.cpp", tick)]:
    (out/name).write_text(t, encoding="utf8", newline="\n")
