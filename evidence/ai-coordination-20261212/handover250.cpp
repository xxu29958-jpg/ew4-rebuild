// Inspect the AI handover after ending an already played player turn on a copy.
// Takes assets and a decision checkpoint, writes a TSV on stdout. An optional
// fresh path receives the final state for isolated continuation diagnostics.
// With a prefix and two tick numbers, save just those pre-decision cuts
// and emit the matching prefix through the last tick.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_execution.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_production.hpp"
#include "rules/country_turn.hpp"
#include "rules/battle_turn.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include "runtime/battle_messages.hpp"
#include <fstream>
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>



static int step53 = 0;
static void note53(int seat, std::string_view name, std::int64_t amount) {
    if (name == "g_field" || name.starts_with("u_"))
        std::cerr << "OP\t" << step53 << '\t' << seat << '\t' << name << '\t' << amount << '\n';
}

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
std::string read_text(const fs::path& file) {
    const auto data = tools::read_file(file);
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}
struct Watch final : DecisionObserver {
    int reviewed = 0, nodes = 0, anchor = -1, target = -1, sector = -1, mission = -1;
    int before = -1, after = -1, legal = 0, attackable = 0, threat = 0, guard = 0, step_closer = 0;
    int role = 0, reserve = 0, hp = 0, max_hp = 0, isolated = 0, owner = -1;
    std::string via = "-", planner = "-", oep = "-";
    std::uint64_t unit = 0;
    void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                         std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
    void national_review(const JointDecisionTrace& trace,const CombatSnapshot&) override {
        ++reviewed;
        nodes = trace.nodes_evaluated;
        const auto* chosen=trace.chosen();
        std::cerr<<"REVIEW\t"<<trace.round<<'\t'<<trace.country<<'\t'<<trace.info_set_hash<<'\t'
                 <<nodes<<'\t'<<trace.candidates.size()<<'\t'<<trace.surge_admitted<<'\t'
                 <<trace.chosen_candidate_id<<'\t'<<(chosen?chosen->label:"-")<<'\t'
                 <<(chosen?chosen->total_score:0)<<'\t'<<trace.adjudication_panel_draws<<'\n';
        for(const auto& c:trace.candidates) {
            std::cerr<<"OPTION\t"<<step53<<'\t'<<trace.country<<'\t'<<c.id<<'\t'<<c.label<<'\t'
               <<c.feasible<<'\t'<<bool(c.surge)<<'\t'<<c.nodes_evaluated<<'\t'<<c.root_visits<<'\t'
               <<c.search_horizon<<'\t'<<c.allocator_stage_reached<<'\t'<<c.opponent_reply_coverage<<'\t'
               <<c.base_score<<'\t'<<c.expected_belief_score<<'\t'<<c.worst_belief_score<<'\t'
               <<c.switch_penalty<<'\t'<<c.total_score<<'\t'<<(trace.chosen_candidate_id==c.id)<<'\n';
        }
        if (chosen) for(const auto& order:chosen->directives) {
            std::cerr<<"DIRECTIVE\t"<<trace.round<<'\t'<<trace.country<<'\t'<<order.sector<<'\t'
                     <<int(order.mission)<<'\t'<<order.target<<'\t'<<order.priority<<'\t'
                     <<order.budget_floor.money<<'\t'<<order.budget_floor.industry<<'\t'
                     <<order.committed_round<<'\t'<<order.reviewed_round<<'\t';
            for(auto id:order.assigned_reserves)std::cerr<<id<<',';
            std::cerr<<'\n';
        }
    }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_decision(const OepDecisionTelemetry& d) override { oep = d.outcome; }
    void oep_candidate(int, int attack, bool wait, bool) override { if (!wait && attack >= 0) ++attackable; }
    void opportunity(const CombatSnapshot& b,const CombatDefinitions& defs,int seat,const PlanObservation& obs,
                     const std::optional<AiPlan>& action) override {
        via = obs.source;
        planner = obs.planner_owner;
        anchor = obs.anchor;
        if (!action || action->source < 0 || !b.tiles.at(action->source).unit) return;
        const int from = action->source;
        const auto& actor = *b.tiles.at(from).unit;
        unit = actor.identity;
        hp = actor.strength;
        max_hp = actor.maximum_strength;
        isolated = actor.turns_isolated;
        owner = b.tiles.at(from).country.value_or(-1);
        if (obs.order) {
            target = obs.order->target;
            mission = static_cast<int>(obs.order->mission);
            sector = obs.order->sector;
            reserve = actor.identity == obs.order->reserve_unit;
        }
        for (const auto& [sector_id,d] : b.countries.at(seat).theater_directives) {
            (void)sector_id;
            if (std::ranges::find(d.assigned_reserves,unit) != d.assigned_reserves.end()) ++role;
        }
        if (target >= 0) {
            before = b.grid.distance(from,target);
            after = action->intermediate >= 0 ? b.grid.distance(action->intermediate,target) : -1;
        }
        if (from != anchor || actor.movement <= 0) return;
        const auto vis = compute_theater_visibility(b,defs,seat);
        const auto movement = query_movement(b,defs,from,{seat,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
        for (int t : movement.destinations) {
            if (t == from || b.tiles.at(t).unit) continue;
            ++legal;
            if (target >= 0 && b.grid.distance(t,target)<before) ++step_closer;
        }
        if (target >= 0) threat = threatened_objective(b,defs,seat,target,true,vis);
        guard = reserve_ai_garrison(b,defs,from,true,vis);
    }
    void before_action(const CombatSnapshot&,int,std::string_view,int,int) override {}
    void after_action(const CombatSnapshot&,bool,const AttackResult*) override {}
};


std::string random_state(const runtime::GameState& g) {
    std::ostringstream out;
    out << g.battle_random.state() << '\t' << g.strategy_random.state() << '\t'
        << g.platform_random.state().rear;
    for (auto word : g.platform_random.state().words) out << ',' << word;
    return out.str();
}
bool accepted(const AiCommandResult& settled) {
    if (const auto* move=std::get_if<MovementResult>(&settled.action))
        return move->status==MovementStatus::applied;
    if (const auto* hit=std::get_if<AttackResult>(&settled.action))
        return hit->status==AttackStatus::applied;
    if (const auto* card=std::get_if<CardPurchaseResult>(&settled.action))
        return card->purchased;
    if (const auto* commander=std::get_if<CommanderPurchaseResult>(&settled.action))
        return commander->purchased;
    return std::get<SupplyResult>(settled.action).accepted;
}

struct Actor {
    std::uint64_t id=0;
    int owner=-1, host=-1, hp=0, category=-1, building=-1, sea=-1, transported=-1;
};
Actor at(const CombatSnapshot& b, const CombatDefinitions& d, int tile) {
    Actor x;
    if (tile<0 || tile>=int(b.tiles.size())) return x;
    const auto& cell=b.tiles.at(tile);
    x.host=cell.country.value_or(-1);
    x.building=cell.construction ? cell.construction->type : -1;
    x.sea=cell.terrain_id==1;
    if (cell.unit) {
        x.id=cell.unit->identity;
        x.hp=cell.unit->strength;
        x.owner=cell.force_country().value_or(-1);
        x.category=int(d.armies.at(cell.unit->definition_index).category);
        x.transported=cell.unit->transported;
    }
    return x;
}
void play(const CombatDefinitions& defs, const std::string& content, const fs::path& input, const fs::path& output,
          int first_cut, int last_cut) {
    const auto bytes=tools::read_file(input);
    const auto original=persistence::decode_game_save(bytes,content,defs);
    auto g=original.state;
    const auto& b=g.position;
    const int round=g.battle.round;
    require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.battle.player_won &&
            !g.ai.followup && g.turn.current_country==2 && !computer_turn(b,g.turn.current_country),
            "Expected the player's saved position");
    advance_battle_turn(g.position,defs,g.battle,g.turn,g.battle_random,&g.strategy_random);
    require(g.turn.prompt==TurnPrompt::none && !g.ai.submitted && !g.battle.player_won &&
        computer_turn(b,g.turn.current_country) && candidate_theater_policy(b,g.battle,AiPolicy::enhanced),
        "Expected a pre-decision 1805 save");
    std::cout << "tick\tround\tseat\tdelegated\tmode\tprompt\tunit\tsrc\tdst\tcommand\tcard\taccepted"
                 "\tvia\tplanner\tanchor\ttarget\tsector\tmission\tbefore\tafter\tassigned\treserve\tguard"
                 "\tlegal\tcloser\toep\tattackable\tnodes\treviews\tsrc_hp\tcategory\tembarked\tsea"
                 "\topp_id\topp_country\topp_hp\thost\tsite\twater\tself_loss\tother_loss\tsplash"
                 "\tclaims\tcities\tports\tmoney0\tmoney1\tindustry0\tindustry1\tfood0\tfood1"
                 "\tplan_kind\tprior_followup\tnext_followup\tuid_match\tsame_rng\tbattle\tstrategy\tplatform\n";
    operator_counter = note53;
    int tick=0, queued=0, settled=0, rejected=0, prompts=0, reviews=0;
    Watch last;
    std::string reason;
    std::cerr<<"INPUT\t"<<original.format_version<<'\t'<<round<<'\t'<<g.turn.current_country<<'\t'<<random_state(g)<<'\n';
    for (;;) {
        if (last_cut && tick==last_cut) return;
        if (g.battle.player_won) {reason="terminal";break;}
        if (g.turn.prompt==TurnPrompt::round_notice) {reason="round_boundary";break;}
        if (!computer_turn(b,g.turn.current_country)) {reason="player";break;}
        if (g.turn.prompt==TurnPrompt::none) (void)runtime::present_country_elimination(g);
        require(g.battle.round<=round+1 && ++tick<=6000, "Unfinished handover");
        const int seat=g.turn.current_country;
        const bool delegated=b.delegated_turn;
        const auto before_rng=random_state(g);
        const auto resources=b.countries.at(seat).resources;
        const auto prompt=g.turn.prompt;
        if (tick==first_cut || tick==last_cut) {
            require(prompt==TurnPrompt::none && !g.ai.submitted && !g.ai.followup,"Not an independent decision");
            auto encoded=persistence::encode_game_save(g,original.generation,defs,original.viewport);
            require(persistence::decode_game_save(encoded,content,defs).state==g,"Checkpoint drift");
            const fs::path slice=output.string()+"-"+std::to_string(tick)+".ew4save";
            require(!fs::exists(slice),"Duplicate decision");
            std::ofstream tmp(slice,std::ios::binary);
            tmp.write(reinterpret_cast<const char*>(encoded.data()),std::streamsize(encoded.size()));
            require(bool(tmp),"Checkpoint failed");
        }

        step53 = tick;
        std::optional<runtime::GameState> root53;
        if (!g.ai.submitted && !g.ai.followup && prompt == TurnPrompt::none)
            root53 = g;

        const auto pending=g.ai.submitted;
        const auto follow=g.ai.followup;
        const Actor src0=at(b,defs,pending?pending->source:-1);
        const Actor dst0=at(b,defs,pending?pending->target:-1);
        Watch w;
        AiTickResult tick_result{};
        if (prompt!=TurnPrompt::none) {
            require(prompt==TurnPrompt::country_eliminated || prompt==TurnPrompt::dialogue ||
                    prompt==TurnPrompt::commander_quote, "Unknown prompt");
            acknowledge_turn_prompt(g.position,defs,g.battle,g.turn,g.battle_random);
            ++prompts;
        } else {
            decision_observer=&w;
            tick_result=runtime::advance_computer_play(g,defs,AiPolicy::enhanced);
            decision_observer=nullptr;
        }
        require(w.nodes<=96 && w.reviewed<=1, "Review budget");

        if (w.reviewed && root53) {
            const auto bytes53=persistence::encode_game_save(*root53, original.generation, defs, original.viewport);
            require(persistence::decode_game_save(bytes53,content,defs).state == *root53,"Review changed");
            const fs::path path53=output.parent_path() / ("cycle"+std::to_string(round)+"step"+std::to_string(tick)+".ew4save");
            require(!fs::exists(path53), "Duplicate EGY review");
            std::ofstream tmp(path53,std::ios::binary);
            tmp.write(reinterpret_cast<const char*>(bytes53.data()),std::streamsize(bytes53.size()));
            require(bool(tmp),"Review save failed");
            std::cerr << "SAVED\t" << tick << '\t' << seat << '\n';
        }

        reviews+=w.reviewed;
        const int mode=int(tick_result.status);
        const bool acted=tick_result.action.has_value();
        const auto plan=tick_result.plan.value_or(AiPlan{});
        const auto command=acted ? pending : g.ai.submitted;
        const int src=command?command->source:plan.source;
        const int dst=command?command->target:plan.intermediate;
        const auto a=acted?src0:at(b,defs,src);
        const auto z=acted?dst0:at(b,defs,dst);
        const auto& obs=acted?last:w;
        int ok=-1,match=-1,own=0,enemy=0,splash=0,claims=0,cities=0,ports=0;
        if (acted) {
            const auto& result=*tick_result.action;
            require(pending && *pending==result.command && result.command.country==seat,"Queue mismatch");
            ++settled;
            ok=accepted(result);
            rejected+=!ok;
            if (std::holds_alternative<MovementResult>(result.action) && ok) {
                const auto& move=std::get<MovementResult>(result.action);
                match=a.id && a.id==at(b,defs,dst).id;
                require(match==1 && a.owner==seat,"Wrong arrival");
                for (const auto& ch:move.territory_changes) {
                    const auto& tile=b.tiles.at(ch.tile);
                    if ((tile.terrain_id==1 && !tile.construction) || ch.before==seat || ch.after!=seat) continue;
                    ++claims;
                    if (tile.construction && tile.construction->type==0) ++cities;
                    if (tile.construction && tile.construction->type==3) ++ports;
                }
            }
            if (const auto* hit=std::get_if<AttackResult>(&result.action);hit && ok) {
                require(a.id && z.id && a.owner==seat && hit->damage_steps.size()>=2, "Missing combatants");
                own=std::min(a.hp,hit->damage_steps[0].damage);
                enemy=std::min(z.hp,hit->damage_steps[1].damage);
                splash=hit->side_damage;
            }
        } else if (g.ai.submitted && prompt==TurnPrompt::none) {
            ++queued;
            require(!pending && g.ai.submitted->country==seat, "Double submission");
            if (g.ai.submitted->kind==AiCommandKind::move) {
                require(plan.source==src && plan.intermediate==dst && a.id && a.owner==seat, "Movement not as planned");
                if (w.unit) require(a.id==w.unit,"Mismatched actor");
            }
            last=w;
        }
        const auto ended=b.countries.at(seat).resources;
        const auto rng=random_state(g);
        std::cout<<tick<<'\t'<<round<<'\t'<<seat<<'\t'<<delegated<<'\t'<<mode<<'\t'<<int(prompt)<<'\t'<<a.id
                 <<'\t'<<src<<'\t'<<dst<<'\t'<<(command?int(command->kind):0)<<'\t'<<(command?command->card:-1)<<'\t'<<ok
                 <<'\t'<<obs.via<<'\t'<<obs.planner<<'\t'<<obs.anchor<<'\t'<<obs.target<<'\t'<<obs.sector
                 <<'\t'<<obs.mission<<'\t'<<obs.before<<'\t'<<obs.after<<'\t'<<obs.role<<'\t'<<obs.reserve<<'\t'<<obs.guard
                 <<'\t'<<obs.legal<<'\t'<<obs.step_closer<<'\t'<<obs.oep<<'\t'<<obs.attackable
                 <<'\t'<<w.nodes<<'\t'<<w.reviewed<<'\t'<<a.hp<<'\t'<<a.category<<'\t'<<a.transported<<'\t'<<a.sea
                 <<'\t'<<z.id<<'\t'<<z.owner<<'\t'<<z.hp<<'\t'<<z.host<<'\t'<<z.building<<'\t'<<z.sea
                 <<'\t'<<own<<'\t'<<enemy<<'\t'<<splash<<'\t'<<claims<<'\t'<<cities<<'\t'<<ports
                 <<'\t'<<resources.money<<'\t'<<ended.money<<'\t'<<resources.industry<<'\t'<<ended.industry
                 <<'\t'<<resources.food<<'\t'<<ended.food<<'\t'<<(tick_result.plan?int(plan.kind):-1)
                 <<'\t'<<(follow?int(follow->kind):-1)<<'\t'<<(g.ai.followup?int(g.ai.followup->kind):-1)
                 <<'\t'<<match<<'\t'<<(before_rng==rng)<<'\t'<<rng<<'\n';
    }
    require(!last_cut, "Handover ended before cut");
    require(queued==settled && !g.ai.submitted, "Unsettled submission");
    require(persistence::encode_game_save(original.state,original.generation,defs,original.viewport)==bytes, "Save changed");
    std::cerr<<"END\t"<<reason<<'\t'<<tick<<'\t'<<queued<<'\t'<<settled<<'\t'<<rejected<<'\t'<<prompts<<'\t'<<reviews
             <<'\t'<<g.battle.round<<'\t'<<g.turn.current_country<<'\t'<<int(g.turn.prompt)<<'\t'<<random_state(g)<<'\n';
    if (!output.empty()) {
        const auto final=persistence::encode_game_save(g,original.generation,defs,original.viewport);
        require(persistence::decode_game_save(final,content,defs).state==g, "State drift on reload");
        require(!fs::exists(output),"Output exists");
        std::ofstream f(output,std::ios::binary);
        f.write(reinterpret_cast<const char*>(final.data()),std::streamsize(final.size()));
        require(bool(f),"Output write failed");
    }
}
}
int main(int argc,char** argv) try {
    require(argc==3 || argc==4 || argc==6, "assets checkpoint [fresh output | prefix first last]");
    const int first=argc==6 ? std::stoi(argv[4]) : 0;
    const int last=argc==6 ? std::stoi(argv[5]) : 0;
    require(argc!=6 || (first>0 && last>=first && last<=6000), "Bad decision range");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto id=read_text(assets/"content-id.txt");
    play(defs,id,argv[2],argc>=4 ? fs::path(argv[3]) : fs::path{},first,last);
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
