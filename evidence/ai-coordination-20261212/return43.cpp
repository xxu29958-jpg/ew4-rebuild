// In-memory conditional country openings from a closed 1805 round-limit save.
// One actor nation at a time. No world replay. Do not infer historical unit IDs.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_execution.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_production.hpp"
#include "rules/country_turn.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>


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

void inspect(const CombatDefinitions& defs, const std::string& content_id, const fs::path& file,
             int seat, int phases) {
    const auto bytes = tools::read_file(file);
    const auto saved = persistence::decode_game_save(bytes,content_id,defs);
    auto w = saved.state;
    auto& board = w.position;
    require(phases >= 1 && phases <= 2 && saved.format_version==29 && w.battle.round==1000 &&
            w.battle.round_limit==999 && w.battle.player_won==false && !w.ai.submitted && !w.ai.followup &&
            board.countries.at(seat).ai_controlled && !board.delegated_turn, "invalid starting state");
    w.battle.round_limit=999 + phases;
    w.battle.player_won.reset();
    require(!refresh_battle_result(board,w.battle),"not resumable");
    const std::string name = file.parent_path().filename().string();
    for (int phase=0; phase<phases; ++phase) {
        w.turn=BattleTurnCursor{seat};
        if (phase) ++w.battle.round;
        const auto start=begin_country_turn(board,defs,seat,w.battle.round);
        int moves=0, waits=0, ticks=0, reviewed=0, nodes=0;
        require(candidate_theater_policy(board,w.battle,AiPolicy::enhanced), "wrong policy");
        while (w.turn.current_country==seat && !w.battle.player_won &&
               (first_ai_unit(board,seat) || w.ai.followup)) {
            require(++ticks<1500 && !w.ai.submitted, "pending action or excessive ticks");
            const auto r1=w.battle_random.state();
            const auto r2=w.platform_random.state();
            const auto r3=w.strategy_random.state();
            Watch watch;
            decision_observer=&watch;
            auto result=advance_ai_tick(board,defs,w.battle,w.turn,w.headquarters,w.ai,w.bounds,
                                        w.battle_random,w.platform_random,false,AiPolicy::enhanced,&w.strategy_random);
            decision_observer=nullptr;
            reviewed+=watch.reviewed;
            nodes+=watch.nodes;
            const bool fixed=r1==w.battle_random.state() && r2==w.platform_random.state() && r3==w.strategy_random.state();
            if (w.turn.current_country!=seat) break;
            const auto plan=result.plan.value_or(AiPlan{});
            const int from=plan.source, dst=plan.intermediate;
            auto command=w.ai.submitted;
            bool applied=false;
            int status=-1, changed=0, host=-1, claim=-1, access=-1;
            int transient=0, cities=0, ports=0, recovered=0, occupied=0, footprint=0;
            int category=-1, embarked=-1, origin_sea=-1, destination_sea=-1;
            int own_loss=0, opponent_loss=0, first_hp=0, second_hp=0;
            const int src=command?command->source:from, dest=command?command->target:dst;
            std::uint64_t id=watch.unit;
            if (command) {
                const auto& c=*command;
                if (c.kind==AiCommandKind::move || c.kind==AiCommandKind::attack || c.kind==AiCommandKind::steady_attack) {
                    const auto& actor=board.tiles.at(src).unit.value();
                    id=actor.identity;
                    first_hp=actor.strength;
                    category=static_cast<int>(defs.armies.at(actor.definition_index).category);
                    embarked=actor.transported;
                    origin_sea=board.tiles.at(src).terrain_id==1;
                    destination_sea=board.tiles.at(dest).terrain_id==1;
                    const auto& cell=board.tiles.at(dest);
                    host=cell.country.value_or(-1);
                    claim=can_claim_territory(board,seat,cell);
                    access=host>=0 && diplomatic_status(board,seat,host)==DiplomaticStatus::military_access;
                    second_hp=cell.unit ? cell.unit->strength : 0;
                }
                auto outcome=settle_ai_command(board,defs,w.battle,w.turn,w.headquarters,w.ai,
                                               w.battle_random,w.platform_random,AiPolicy::enhanced);
                if (command->kind==AiCommandKind::move) {
                    const auto& m=std::get<MovementResult>(outcome.action);
                    applied=m.status==MovementStatus::applied;
                    require(applied && board.tiles.at(command->target).unit &&
                            board.tiles.at(command->target).unit->identity==watch.unit &&
                            command->source==from && command->target==dst,"mover/action mismatch");
                    ++moves;
                    changed=static_cast<int>(m.territory_changes.size());
                    for(const auto& ch:m.territory_changes) {
                        const auto& tile=board.tiles.at(ch.tile);
                        if(tile.terrain_id==1 && !tile.construction) { ++transient; continue; }
                        ++footprint;
                        if (ch.after==seat && ch.before!=seat) ++occupied;
                        if (ch.before==seat && ch.after!=seat) ++recovered;
                        if(tile.construction && tile.construction->type==0) ++cities;
                        if(tile.construction && tile.construction->type==3) ++ports;
                    }
                    status=applied;
                } else if (const auto* hit=std::get_if<AttackResult>(&outcome.action)) {
                    status=hit->status==AttackStatus::applied;
                    if(status) {
                        own_loss=std::min(first_hp,hit->damage_steps.at(0).damage);
                        opponent_loss=std::min(second_hp,hit->damage_steps.at(1).damage);
                    }
                } else if (const auto* purchase=std::get_if<CardPurchaseResult>(&outcome.action)) {
                    status=purchase->purchased;
                } else if (const auto* supply=std::get_if<SupplyResult>(&outcome.action)) {
                    status=supply->accepted;
                } else status=std::get<CommanderPurchaseResult>(outcome.action).purchased;
            } else {
                require(result.status==AiTickStatus::waited, "nonstandard unsubmitted update");
                ++waits;
            }
            std::cout << name << '\t' << seat << '\t' << phase+1 << '\t' << ticks << '\t' << id
              << '\t' << watch.hp << '\t' << watch.max_hp << '\t' << watch.isolated << '\t' << watch.owner
              << '\t' << watch.anchor << '\t' << watch.via << '\t' << watch.sector << '\t' << watch.mission
              << '\t' << watch.target << '\t' << watch.role << '\t' << watch.reserve << '\t' << watch.guard
              << '\t' << watch.before << '\t' << watch.after << '\t' << watch.legal << '\t' << watch.step_closer
              << '\t' << watch.threat << '\t' << watch.planner << '\t' << watch.oep << '\t' << watch.attackable
              << '\t' << src << '\t' << dest << '\t' << (command ? static_cast<int>(command->kind):0)
              << '\t' << applied << '\t' << fixed << '\t' << status << '\t' << host << '\t' << claim << '\t' << access
              << '\t' << changed << '\t' << own_loss << '\t' << opponent_loss << '\t' << watch.nodes
              << '\t' << category << '\t' << embarked << '\t' << origin_sea << '\t' << destination_sea
              << '\t' << transient << '\t' << footprint << '\t' << occupied << '\t' << recovered
              << '\t' << cities << '\t' << ports << '\n';
        }
        std::cerr << name << ' ' << seat << ' ' << phase+1 << " ready=" << start.refreshed_units.size()
                  << " reviews=" << reviewed << " nodes=" << nodes << " moves=" << moves << " waits=" << waits
                  << " ticks=" << ticks << '\n';
        require(w.turn.current_country==seat && !w.ai.submitted && !w.ai.followup && !first_ai_unit(board,seat),
                "country turn did not finish locally");
        if(phase+1<phases) finish_country_turn(board,defs,seat,w.battle_random);
    }
    require(persistence::encode_game_save(saved.state,saved.generation,defs,saved.viewport)==bytes,"source drifted");
}
}
int main(int argc,char** argv) try {
    require(argc>=5 && (argc-2)%3==0, "asset_root (final_save seat phase_count)+");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto content=read_text(assets/"content-id.txt");
    std::cout << "game\tseat\tphase\ttick\tunit\thp\tmaximum\tisolated\towner\tanchor\tvia\tsector\tmission\ttarget"
                 "\tassigned\treserve\tguard\tbefore\tafter\tlegal\tcloser\tthreat\tplanner\toep\tattackable"
                 "\tfrom\tto\tcommand\tmoved\tfixed_plan_rng\taccepted\thost\tclaim\taccess\ttransfers\town_loss\tenemy_loss\tnodes"
                 "\tcategory\tembarked\torigin_sea\tdest_sea\topen_sea_markers\tother_changes\tclaimed\treleased\tcities\tports\n";
    for(int k=2;k<argc;k+=3)
        inspect(defs,content,argv[k],std::stoi(argv[k+1]),std::stoi(argv[k+2]));
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
