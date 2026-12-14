// Diagnostic only. Read the same frozen observations, never submit an order.
static void check(bool condition,const std::string& msg) {
    if (!condition) throw std::logic_error(msg);
}
static void print_pool(const std::string& key,const char* mode,const JointDecisionTrace& t,int prep,int worlds) {
    check(t.chosen() && t.nodes_evaluated<=96,key+" invalid search");
    int total=0;
    for(const auto& c:t.candidates) {
        total+=c.nodes_evaluated;
        check(c.feasible || c.nodes_evaluated==0,key+" rejected row spent");
        std::cout<<key<<'\t'<<mode<<'\t'<<t.info_set_hash<<'\t'<<t.adjudication_mode<<'\t'
                 <<t.adjudication_panel_draws<<'\t'<<t.adjudication_finalists<<'\t'<<t.nodes_evaluated
                 <<'\t'<<prep<<'\t'<<worlds<<'\t'<<c.id<<'\t'<<c.label<<'\t'
                 <<(c.surge?'U':c.from_widening?'W':'P')<<'\t'<<c.feasible<<'\t'<<c.infeasibility_reason
                 <<'\t'<<c.allocator_stage_reached<<'\t'<<c.root_visits<<'\t'<<c.search_horizon
                 <<'\t'<<c.nodes_evaluated<<'\t'<<c.base_score<<'\t'<<c.total_score
                 <<'\t'<<(&c==t.chosen())<<'\t'<<order_signature(c)<<'\n';
    }
    check(total==t.nodes_evaluated,key+" lost cost");
}
int main(int argc,char** argv)try {
    if(argc!=3 || !CandidateDecision::built)return 2;
    const fs::path assets=argv[1],folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string key,expected;
    int seat,paired;
    std::cout<<"key\tarm\tinfo\tmode\tdraws\tfinalists\ttotal\tpreparations\tinitial_worlds\trow\tlabel\ttype"
                "\tlegal\treason\tstage\tvisits\tdepth\tnodes\tbase\tscore\twon\tplan\n";
    while(std::cin>>key>>seat>>paired>>expected) {
        const auto bytes=tools::read_file(folder/(key+".ew4save"));
        const auto original=persistence::decode_game_save(bytes,cid,d);
        const auto& g=original.state;
        check(g.turn.current_country==seat && !g.ai.submitted && original.format_version==29,key);
        const CandidateDecision scope(seat,true);
        const auto on=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
        check(on.chosen() && digest(order_signature(*on.chosen()))==expected,key+" stored signature mismatch");
        print_pool(key,"11",on,0,0);
        if(paired) {
            auto& trial=d.ai_ablation.operator_trial;
            trial.seat=seat;
            trial.override_operators=true;
            trial.mask=2U;
            const auto off=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            trial={};
            check(on.surge_admitted && !off.surge_considered && off.info_set_hash==on.info_set_hash,key+" masks");
            print_pool(key,"10",off,0,0);
            JointCandidatePool all,without;
            for (const auto& c:on.candidates) {
                all.roots.push_back(c);
                all.canonical_count+=!c.from_widening;
                if(c.surge) continue;
                without.roots.push_back(c);
                without.canonical_count+=!c.from_widening;
            }
            check(all.roots.size()==without.roots.size()+1,key+" U cardinality");
            const auto batch=evaluate_theater_joint_batch(g.position,d,g.battle,seat,false,{all,without});
            check(batch.preparations==1 && batch.initial_world_builds==1 && batch.supplied.size()==2,key+" batch prep");
            int index=0;
            for(const auto* reference:{&on,&off}) {
                const auto& r=batch.supplied[index];
                print_pool(key,index?"shared-minus-U":"shared",r,batch.preparations,batch.initial_world_builds);
                check(r.chosen() && r.info_set_hash==reference->info_set_hash &&
                      order_signature(*r.chosen())==order_signature(*reference->chosen()) &&
                      r.nodes_evaluated==reference->nodes_evaluated,key+" batch choice");
                ++index;
            }
        }
        check(bytes==persistence::encode_game_save(g,original.generation,d,original.viewport),key+" mutated");
    }
}catch (const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
