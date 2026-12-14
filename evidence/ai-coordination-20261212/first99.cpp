// Compare the retained action with a legal arrival on a copy of the same board.
#define main original_oep_suite
#include "oep_tactics_test.cpp"
#undef main
#include "rules/attack_targets.hpp"
int main(){
    using namespace ew4::rules;
    using namespace oep_detail;
    using enum DiplomaticStatus;
    const auto defs=make_defs();
    constexpr int src=18, land=19, target=20, peer=21;
    for (int sample=0;sample<4;++sample) {
        auto tb=make_board(8,5,true);
        auto& b=tb.pos;
        b.countries[2].relationship_group=3;
        b.diplomacy[{0,2}].status=sample==3?war:neutral;
        b.diplomacy[{1,2}].status=sample==1||sample==2?war:neutral;
        b.tiles[src].unit=make_unit(b,defs,0,100);
        b.tiles[target].unit=make_unit(b,defs,0,100);
        change_territory_owner(b,peer,2);
        b.tiles[peer].unit=make_unit(b,defs,0,100);
        if (sample==2) b.tiles[target].unit->base_morale=b.tiles[target].unit->morale=-2;
        if (sample==3) {
            b.tiles[src].unit->base_morale=b.tiles[src].unit->morale=-2;
            for (int dir:{1,4}){
                const int t=b.grid.neighbors(land)[dir];
                change_territory_owner(b,t,2);
                b.tiles[t].unit=make_unit(b,defs,0,100);
            }
        }
        auto seen=compute_theater_visibility(b,defs,0);
        std::fill(seen.begin(),seen.end(),std::uint8_t{1});
        const CandidateDecision decision(0,true);
        const auto scan=scan_board_tactically(b,defs,0,tb.bounds,seen,nullptr);
        const auto tiers=classify_unit_tiers_with_scan(b,defs,0,tb.bounds,nullptr,seen,scan);
        ClusterContext ctx{};
        check(build_cluster_context(b,defs,0,tb.bounds,nullptr,seen,scan,tiers,src,true,{},ctx),"projection");
        const auto k=ctx.tile_map.find(land), t=ctx.tile_map.find(target);
        int prior=-1, present=0;
        for(int i=0;i<ctx.action_counts[0];++i) {
            const auto& a=ctx.actions[0][i];
            if(a.kind==OepActionKind::move_attack && a.landing_idx==k && a.target_idx==t) {
                prior=a.prior_score;
                ++present;
            }
        }
        OepAction request{};
        request.kind=OepActionKind::move_attack;
        request.landing_idx=k;
        request.target_idx=t;
        const bool extracted=action_to_live_plan(ctx,b,defs,0,seen,0,request).has_value();
        auto state=ctx.initial_state;
        check(sim_execute_move(ctx,state,1,0,k),"simulated landing");
        const auto local=sim_execute_attack(ctx,state,1,0,t);
        const auto step=execute_movement(b,defs,0,src,land,tb.battle,tb.battle_rng,tb.platform_rng);
        check(step.status==MovementStatus::applied,"real landing");
        const auto list=attack_targets(b,defs,land);
        const bool legal=std::find(list.begin(),list.end(),target)!=list.end();
        int ref=-1;
        std::cout<<"case "<<sample<<" present "<<present<<" legal "<<legal<<" first "<<extracted<<" prior "<<prior;
        if(legal) {
            const auto exchange=resolve_damage_exchange(b,defs,land,target);
            BattleRandom random(11);
            const auto paid=calculate_damage(exchange,random);
            const int gave=paid.damage_to_defender, took=paid.damage_to_attacker;
            ref=static_cast<int>(gave*1.4f)-static_cast<int>(took*1.15f)+(has_opposed_enemies(b,target)?22:0);
            std::cout<<" settled "<<gave<<"/"<<took<<" sim "<<local.dealt<<"/"<<local.taken;
        }
        std::cout<<" settled_prior "<<ref<<" morale "<<b.tiles[land].unit->morale<<"/"<<b.tiles[target].unit->morale<<'\n';
    }
    return 0;
}
