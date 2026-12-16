// Compile this offline file with the generated observation copy, never
// with a client. Reads pre-action checkpoints. Every alternate commit is
// made on a new in-memory copy. No alternate enters the actual decision.
#include "watch226.inc"
#include "rules/ai_oep_internal.hpp"
#include "rules/attack_targets.hpp"

namespace {
using namespace ew4::rules::oep_detail;
struct Task {
    int source, target, seat;
    std::uint64_t id;
    const runtime::GameState* original;
    bool received=false;
    std::vector<int> stops;
} task;

template<class... Args> void record(const char* stage, const Args&... args) {
    std::cout<<stage;
    ((std::cout<<'\t'<<args),...);
    std::cout<<'\n';
}

int world(const ClusterContext& ctx,int t) {
    return t<0 ? -1 : ctx.initial_state.tiles.at(t).world_tile;
}

void assess(const ClusterContext& initial, OepGenome proposal,
            const OepAction& action, int slot,
            std::span<const std::uint8_t> vis, const char* stage) {
    // One changed gene, no change to sequencing or peer actions.
    auto c=initial;
    const auto& board=*c.board;
    const auto& defs=*c.defs;
    const int landing=world(c,action.landing_idx);
    const int target=world(c,action.target_idx);
    const auto projected=action_to_live_plan(c,board,defs,c.country,vis,0,action);
    const int pick=slot<0?1:slot;
    require(pick < c.action_counts[0],"no spare cell to hold diagnostic");
    c.actions[0][pick]=action;
    proposal.action_idx[0]=static_cast<std::int8_t>(pick);
    if (slot<0) proposal.blitz_idx[0]=0;
    proposal.signature=compute_genome_signature(proposal,c.initial_state.friendly_count);
    LocalClusterState state;
    const auto base=simulate_ply1_genome(c,proposal,state);
    proposal.ply1_score=base.score;
    evaluate_flexible_horizon(c,proposal,state,true,nullptr);
    const auto& u=state.friendlies[0];
    record(stage,slot,int(action.kind),landing,target,bool(projected),base.illegal_wait_degrades,
           world(c,u.tile_idx),int(u.strength),int(u.movement),u.transported,base.score,proposal.ply2_delta,
           proposal.ply3_gain,proposal.has_ply2,proposal.has_ply3,proposal.total_score,
           proposal.potential_delta,proposal.rank_key);
}
} // namespace

namespace evidence226 {
using namespace ew4::rules::oep_detail;
void compare(const ClusterContext& c, const OepGenome& best, std::span<const std::uint8_t> vis) {
    require(!task.received && c.theater_rollout && c.country==task.seat && c.friendly_world_tiles[0]==task.source &&
            c.directive_target==task.target,"changed decision");
    require(*c.board==task.original->position,"not the same game position");
    for (int j=0;j<c.initial_state.friendly_count;++j) {
        require(c.actions[j][best.action_idx[j]].kind==OepActionKind::wait,"not an all-wait plan");
    }
    task.received=true;
    record("W",best.ply1_score,best.ply2_delta,best.ply3_gain,best.total_score,best.rank_key);
    for (int j=0;j<c.action_counts[0];++j) assess(c,best,c.actions[0][j],j,vis,"R");
    for (int t:task.stops){
        const int id=c.tile_map.find(t);
        if (id<0) {
            record("OUT",t);
            continue;
        }
        const auto it=std::find_if(c.actions[0].begin(),c.actions[0].begin()+c.action_counts[0],
            [&](const OepAction& a){return a.kind==OepActionKind::move_only && a.landing_idx==id;});
        if(it!=c.actions[0].begin()+c.action_counts[0]) continue;
        OepAction move{OepActionKind::move_only,static_cast<std::int8_t>(id)};
        assess(c,best,move,-1,vis,"EX");
    }
}
} // namespace evidence226

int main(int argc,char** argv)try {
    static_assert(CandidateDecision::built);
    require(argc==2,"assets");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto content=read_text(assets/"content-id.txt");
    std::string label,path;
    int seat,src,objective;
    std::uint64_t id;
    while (std::cin>>label>>seat>>src>>objective>>id>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        const auto original=persistence::decode_game_save(bytes,content,defs);
        const auto& snapshot=original.state;
        const auto& board=snapshot.position;
        require(snapshot.turn.prompt==TurnPrompt::none && !snapshot.ai.submitted && !snapshot.ai.followup &&
                !snapshot.battle.player_won && computer_turn(board,seat) && snapshot.turn.current_country==seat &&
                candidate_theater_policy(board,snapshot.battle,AiPolicy::enhanced),"wrong state");
        const auto& unit=*board.tiles.at(src).unit;
        require(commands_unit(board,seat,src) && unit.identity==id,"wrong actor");
        const auto vis=compute_theater_visibility(board,defs,seat);
        const bool known=is_tile_directly_visible(board,vis,objective);
        const auto& goal=board.tiles.at(objective);
        record("CASE",label,snapshot.battle.round,seat,src,id,objective,known,
               known?goal.country.value_or(-1):-1,known && goal.unit?goal.unit->identity:0,
               known?goal.force_country().value_or(-1):-1,board.grid.distance(src,objective),
               unit.strength,unit.movement,unit.transported);
        task={src,objective,seat,id,&snapshot};
        auto query=query_movement(board,defs,src,{seat,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
        for (int dest:query.destinations) {
            if (src==dest || !is_tile_directly_visible(board,vis,dest) || board.tiles.at(dest).unit) continue;
            task.stops.push_back(dest);
            auto copy=snapshot;
            auto& b=copy.position;
            const auto r=execute_movement(b,defs,seat,src,dest,copy.battle,copy.battle_random,copy.platform_random,
                                          false,&copy.headquarters,vis);
            const auto& tile=b.tiles.at(dest);
            const bool there=r.status==MovementStatus::applied && tile.unit &&
                             tile.unit->identity==id && tile.force_country()==seat;
            record("LIVE",dest,b.grid.distance(dest,objective),int(r.status),there,there?tile.unit->strength:-1,
                   there?tile.unit->movement:-1,there?int(tile.unit->transported):-1,
                   random_state(snapshot)==random_state(copy),tile.country.value_or(-1),
                   there?static_cast<int>(attack_targets(b,defs,dest,compute_theater_visibility(b,defs,seat)).size()):-1);
        }
        Watch observe;
        auto actual=snapshot;
        decision_observer=&observe;
        const auto decision=runtime::advance_computer_play(actual,defs,AiPolicy::enhanced);
        decision_observer=nullptr;
        require(decision.plan && decision.plan->source==src && observe.unit==id &&
                decision.plan->intermediate==src && int(decision.status)==6 && observe.target==objective &&
                observe.nodes==0 && observe.reviewed==0,"wait not reproduced");
        record("END",observe.planner,observe.oep,task.received,observe.guard,observe.legal,observe.step_closer,
               random_state(snapshot)==random_state(actual));
        require(persistence::encode_game_save(snapshot,original.generation,defs,original.viewport)==bytes,"source drift");
    }
    return std::cin.eof() && std::cout?0:2;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
