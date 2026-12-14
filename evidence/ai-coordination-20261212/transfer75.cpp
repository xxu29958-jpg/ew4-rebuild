// Offline migration trace. Compile next to parents52-capture.cpp (or add this evidence directory to /I).
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
#include <bit>

using namespace ew4::rules::theater_search;
using namespace ew4::rules::theater_joint_detail;

struct Record {
    std::ostringstream data;
    template<class... T> void part(const T&... x) { ((data<<x<<','),...); data<<'|'; }
    void real(double x) { part(std::bit_cast<std::uint64_t>(x)); }
    std::string hash() const { return digest(data.str()); }
};

int main(int argc,char**argv) try {
    if(argc!=2 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tinput\tversion\tprompts\tready\tround\tseat\tcontacts\tsupport\thypotheses\tvirtual\tbelief\tworlds"
               "\tcandidates\tnodes\tscreen\tdeepen\tfinal\tdraws\tchoice\tplans\tcommand\tapplied"
               "\trng0\trng1\trng2\tplanned\tsettled\tns\n";
    std::string key,hash,path;
    while(std::cin>>key>>hash>>std::ws && std::getline(std::cin,path)){
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        auto ready=orig.state;
        std::string prompts;
        while(ready.turn.prompt!=TurnPrompt::none){
            if(prompts.size()>=64)throw std::logic_error("prompts "+key);
            prompts+=std::to_string(int(ready.turn.prompt));
            acknowledge_turn_prompt(ready.position,d,ready.battle,ready.turn,ready.battle_random);
        }
        auto g=ready;
        const int seat=g.turn.current_country;
        if(g.ai.submitted || g.battle.player_won || g.turn.prompt!=TurnPrompt::none ||
           !computer_turn(g.position,seat))throw std::logic_error("phase "+key);
        Record prior,worlds,plans;
        int support=0,hypotheses=0,ghosts=0,contacts=0;
        {
            CandidateDecision active(seat,true);
            const auto& b=g.position;
            auto visible=compute_theater_visibility(b,d,seat);
            auto belief=build_theater_belief_state(b,d,g.battle,seat,visible);
            prior.part(belief.info_set_hash,belief.enemy_sample_seed);
            for(const auto& [owner,n]:belief.hostile_strategies){
                prior.part(owner,n.hypotheses.size());
                for(const auto& h:n.hypotheses){
                    ++hypotheses;
                    prior.part(int(h.strategy),h.push_sector);
                    prior.real(h.probability);
                }
                for(const auto& [k,f]:n.fronts){
                    prior.part(k,f.unseen_anchor);
                    prior.real(f.marginal_allocation);
                    for(double a:f.allocation)prior.real(a);
                    for(double a:f.hidden_strength)prior.real(a);
                    for(int s:f.unseen_sites)prior.part(s);
                }
            }
            for(const auto& c:belief.vanished_contacts){
                ++contacts;
                int assigned=0;
                prior.part(c.identity,c.raw_strength,c.discounted_strength,c.present_prob_permille,c.map_tile,c.map_sector);
                for(const auto& m:c.distribution){
                    ++support;
                    assigned+=m.prob_permille;
                    prior.part(m.tile,m.sector,m.prob_permille,m.turn_distance);
                }
                if(assigned!=c.present_prob_permille)
                    std::cerr<<"mass\t"<<key<<'\t'<<c.identity<<'\t'<<assigned<<'\t'<<c.present_prob_permille<<'\n';
            }
            for(const auto& s:belief.sector_beliefs){
                prior.part(s.sector,s.expected_hidden_strength,s.untracked_mobile_strength,s.stddev_hidden_strength,
                           s.upper_90_hidden_strength,s.unobserved_site_strength,s.contact_count_expected_milli,
                           s.recon_uncertainty,int(s.posture.map_posture),s.posture.entropy_milli);
                for(int x:s.posture.prob_permille)prior.part(x);
            }
            std::map<int,TileBelief> sorted(belief.tile_beliefs.begin(),belief.tile_beliefs.end());
            for(const auto& [k,t]:sorted)
                prior.part(k,t.expected_strength,t.max_contact_strength,t.presence_prob_permille,t.entropy_milli,
                           t.dominant_owner,int(t.dominant_category),t.min_range,t.max_range,t.is_sea_domain,t.transported);
            for(const auto& r:belief.hot_recon_blocks)
                prior.part(r.block_x,r.block_y,r.center_tile,r.sector,r.unknown_tiles,r.exploration_potential);
            auto pool=collect_reserve_pool(b,d,seat,visible,b.countries.at(seat).theater_directives);
            ReachabilityCache reach(b,d,visible,JointSearchConfig{}.reserve_reach_turns);
            auto topology=theater_connectivity(b);
            auto sectors=build_sector_summaries(b,d,g.battle,seat,pool,visible,belief,reach,*topology);
            auto initial=build_initial_world(b,d,seat,sectors,{topology,&topology->land});
            auto observed=build_observed_world(initial,sectors);
            for(int i=0;i<12;++i){
                auto w=sample_belief_determinization(b,belief,observed,i);
                worlds.part(i,w.sectors.size());
                for(const auto& s:w.sectors){
                    worlds.part(s.sector,s.own_strength,s.enemy_strength,s.lead_enemy_unit_id,s.lead_enemy_tile,
                                s.subfront_count,s.primary_subfront,s.defend_value,s.best_attack_target);
                    for(const auto& a:s.visible_enemies){
                        ghosts+=a.is_virtual;
                        worlds.part(a.id,a.tile,a.owner,a.is_virtual,a.strength,a.accounted_front);
                    }
                }
            }
        }
        if(g!=ready)throw std::logic_error("mutation "+key);
        JointDecisionTrace t;
        const auto start=Clock::now();
        const auto tick=runtime::advance_computer_play(g,d,AiPolicy::enhanced,&t);
        const auto stop=Clock::now();
        if(t.nodes_evaluated>96)throw std::logic_error("cap "+key);
        plans.part(t.info_set_hash,t.adjudication_mode,t.determinizations_used,t.adjudication_finalists,
                   t.adjudication_panel_horizon,t.adjudication_panel_reply_cap,int(tick.status));
        int spent=0;
        for(const auto& c:t.candidates){
            spent+=c.nodes_evaluated;
            plans.part(c.id,c.label,c.feasible,c.infeasibility_reason,c.nodes_evaluated,c.root_visits,c.belief_draws,
                       c.opponent_reply_coverage,c.panel_reply_cap,c.effective_visits,c.search_horizon,c.risk_support,
                       c.allocator_stage_reached,c.base_score,c.adversary_penalty,c.counter_mitigation_bonus,
                       c.switch_penalty,c.total_score,c.counteraction_kind,c.counter_unit_id,c.counter_from_tile,
                       c.counter_to_tile,c.counter_eta_rounds,c.execution_bindings,c.projected_cities_held_delta,
                       c.projected_supply_delta,c.doctrine_tag,c.commander_attribution,c.expected_belief_score,
                       c.worst_belief_score,c.binding_determinization,c.from_widening);
            for(const auto& a:c.directives){
                plans.part(a.sector,int(a.mission),a.target,a.priority,a.budget_floor.money,a.budget_floor.industry,
                           a.budget_floor.food,a.committed_round,a.reviewed_round,a.lead_commander_id);
                for(auto id:a.assigned_reserves)plans.part(id);
                for(auto [id,tile]:a.reserve_departures)plans.part(id,tile);
            }
            if(c.surge){
                const auto& u=*c.surge;
                plans.part(u.country,u.round,u.sector,u.target,u.approach,u.defender,u.vanguard,u.reserve,u.prep);
            }
        }
        if(spent!=t.nodes_evaluated)throw std::logic_error("bill "+key);
        const auto save=[&](){return sha(persistence::encode_game_save(g,orig.generation,d,orig.viewport));};
        const auto rng1=digest(random_state(g)),planned=save();
        std::ostringstream cmd;
        int ok=-1;
        if(g.ai.submitted){
            const auto c=*g.ai.submitted;
            cmd<<int(c.kind)<<','<<c.country<<','<<c.source<<','<<c.target<<','<<c.card<<','<<c.offer<<','<<c.instant;
            auto step=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            if(!step.action || step.action->command!=c)throw std::logic_error("settlement "+key);
            ok=accepted(*step.action);
        }else cmd<<"-";
        std::cout<<key<<'\t'<<hash<<'\t'<<orig.format_version<<'\t'<<(prompts.empty()?"-":prompts)<<'\t'<<sha(persistence::encode_game_save(ready,orig.generation,d,orig.viewport))
                 <<'\t'<<ready.battle.round<<'\t'<<seat<<'\t'
                 <<contacts<<'\t'<<support<<'\t'<<hypotheses<<'\t'<<ghosts<<'\t'<<prior.hash()<<'\t'<<worlds.hash()
                 <<'\t'<<t.candidates.size()<<'\t'<<spent<<'\t'<<t.screen_nodes_spent<<'\t'<<t.contender_nodes_spent
                 <<'\t'<<t.final_nodes_spent<<'\t'<<t.adjudication_panel_draws<<'\t'<<t.chosen_candidate_id<<'\t'
                 <<plans.hash()<<'\t'<<cmd.str()<<'\t'<<ok<<'\t'<<digest(random_state(ready))<<'\t'<<rng1
                 <<'\t'<<digest(random_state(g))<<'\t'<<planned<<'\t'<<save()<<'\t'
                 <<std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count()<<std::endl;
    }
    PROCESS_MEMORY_COUNTERS m{};
    if(!GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof(m)))return 4;
    std::cerr<<"peak\t"<<m.PeakWorkingSetSize<<'\n';
    return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
