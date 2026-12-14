"""Build a small, public-API-only tactical consumer from the scenario helpers."""
from pathlib import Path
import sys

unit = Path('tests/oep_tactics_test.cpp').read_text(encoding='utf8')
log = Path('evidence/ai-coordination-20261212/directive44.cpp').read_text(encoding='utf8')
p = unit[:unit.index('#ifdef _WIN32')].replace('#include "rules/ai_oep_internal.hpp"', '#include "rules/ai_candidate.hpp"')
p += '\nnamespace {\nusing namespace ew4::rules;\n'
p += unit[unit.index('void check('):unit.index('void set_unit_territory_order')]
p += log[log.index('bool accepted('):log.index('struct Actor {')]
p += r'''
std::string units(const CombatSnapshot& board) {
    std::string result;
    for (std::size_t i = 0; i < board.tiles.size(); ++i) {
        const auto& t = board.tiles[i];
        if (!t.unit) continue;
        if (!result.empty()) result += ',';
        result += std::to_string(*t.force_country()) + "." + std::to_string(t.unit->identity) + "@" +
                  std::to_string(i) + "=" + std::to_string(t.unit->strength);
    }
    return result;
}

void inspect(int sample, bool city, int hp, int defender, int round) {
    auto defs=make_defs();
'''
p += unit[unit.index('    // Register Card 46'):unit.index('    const int w = 10, h = 5;',unit.index('    // Register Card 46'))]
p += r'''
    auto tb=make_board(9,5,true);
    auto& b=tb.pos;
    tb.battle.round=round;
    if(city) b.tiles[22].construction=ConstructionSnapshot{0,2,-1,false,0,125,30,45};
    b.tiles[22].unit=make_unit(b,defs,0,defender);
    b.tiles[14].unit=make_unit(b,defs,2,88);
    b.tiles[21].unit=make_unit(b,defs,2,hp);
    if(city)b.tiles[12].unit=make_unit(b,defs,0,80);

    // Keep one player sector outside the action so the authority can hand
    // over to the opponent. No player unit participates in either arm.
    tb.battle.command_centers={21,0};
    b.countries.at(0).ai_controlled=false;
    b.player_sector=1;
    b.geographic_sectors[0]=1;
    b.delegated_turn=true;
    FrontOrder order;
    order.target=22;
    order.sector=0;
    const AiUnitRequest lead{21,{AiCategory::attack,AiCategory::tactical_move,AiCategory::wait}};
    OepClusterDiagnostics d{};
    std::optional<AiPlan> plan;
    {
        CandidateDecision scope(0,candidate_theater_policy(b,tb.battle,AiPolicy::enhanced));
        check(CandidateDecision::active(0) && commands_unit(b,0,21),"inactive actor");
        const auto vis=compute_theater_visibility(b,defs,0);
        plan=plan_oep_tactical_action(b,defs,tb.battle,0,tb.bounds,lead,&order,vis,nullptr,&d);
    }
    check(plan && d.ran_oep, "missing first command");
    auto record=[&](int i, int seat, const char* kind, int from, int to) {
        std::cout<<sample<<'\t'<<i<<'\t'<<tb.battle.round<<'\t'<<seat<<'\t'<<kind<<'\t'<<from<<'\t'<<to
                 <<'\t'<<d.seed_hash<<'\t'<<d.selected_rank<<'\t'<<plan->source<<'\t'<<plan->intermediate
                 <<'\t'<<plan->destination<<'\t'<<units(b)<<'\t'<<b.tiles[22].country.value_or(-1)
                 <<'\t'<<tb.battle_rng.state()<<'\t'<<tb.strategy_rng.state()<<'\t'<<tb.platform_rng.state().rear
                 <<'\t'<<tb.battle.player_won.has_value()<<'\n';
    };
    record(0,0,"choice",-1,-1);
    if (plan->kind==AiPlanKind::move_attack) {
        const auto vis=compute_theater_visibility(b,defs,0);
        const auto step=execute_movement(b,defs,0,plan->source,plan->intermediate,tb.battle,
                                         tb.battle_rng,tb.platform_rng,true,&tb.hq,vis);
        check(step.status==MovementStatus::applied,"illegal advance");
        record(1,0,"first_move",plan->source,plan->intermediate);
    } else check(plan->kind==AiPlanKind::attack,"unexpected opening");
    const bool moved=plan->kind==AiPlanKind::move_attack;
    const int actor=moved?plan->intermediate:plan->source;
    const int target=moved?plan->destination:plan->intermediate;
    const auto hit=execute_attack(b,defs,{0,actor,target,true,false},tb.battle,tb.hq,tb.battle_rng,tb.platform_rng);
    check(hit.status==AttackStatus::applied,"illegal strike");
    record(2,0,"first_attack",actor,target);
    BattleTurnCursor turn{};
    turn.current_country=0;
    AiExecutionState state{};
    for (int i=3; i<=64; ++i) {
        const int c=turn.current_country;
        if (tb.battle.player_won || tb.battle.round>round || !computer_turn(b,c)) return;
        if (turn.prompt!=TurnPrompt::none) {
            acknowledge_turn_prompt(b,defs,tb.battle,turn,tb.battle_rng);
            continue;
        }
        const auto step=advance_ai_tick(b,defs,tb.battle,turn,tb.hq,state,tb.bounds,tb.battle_rng,
                                        tb.platform_rng,true,AiPolicy::enhanced,&tb.strategy_rng);
        if (step.action) {
            check(accepted(*step.action),"refused command");
            const auto& cmd=step.action->command;
            record(i,c,std::to_string(int(cmd.kind)).c_str(),cmd.source,cmd.target);
        } else if (step.turn) record(i,c,"handover",-1,-1);
        else record(i,c,"no_command",step.plan?step.plan->source:-1,-1);
    }
    throw std::runtime_error("no turn handover");
}
}

int main() try {
    std::cout<<"case\ttick\tround\tseat\tkind\tfrom\tto\tseed\tfirst_rank\tfirst_source\tfirst_step\tfirst_target"
                "\tunits\tholder22\tbattle_rng\tstrategy_rng\tplatform_rear\tterminal\n";
    inspect(29,false,100,50,2);
    inspect(110,true,20,10,4);
    inspect(117,true,20,100,2);
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
'''
with Path(sys.argv[1]).open('x',encoding='utf8',newline='\n') as out:
    out.write(p)
