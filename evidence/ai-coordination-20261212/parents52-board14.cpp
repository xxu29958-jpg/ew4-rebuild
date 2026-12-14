#define main oep_tests_52
#include "oep_tactics_test.cpp"
#undef main
extern int mode52, calls52;
extern std::string case52;
int main() try {
    const auto d=make_defs();
    const CandidateDecision active(0,true);
    for(int actors:{2,3,4,5})for(int category:{0,2})for(int strength:{57,64,93})for(int round:{1,3,7,11}){
        auto tb=make_board(9,5,true);
        tb.battle.round=round;
        auto& b=tb.pos;
        b.tiles[22].unit=make_unit(b,d,0,strength);
        b.tiles[14].unit=make_unit(b,d,2,88);
        b.tiles[21].unit=make_unit(b,d,category,60);
        b.tiles[12].unit=make_unit(b,d,0,80);
        if(actors>=3)b.tiles[20].unit=make_unit(b,d,3,60);
        if(actors>=4)b.tiles[30].unit=make_unit(b,d,2,65);
        if(actors>=5)b.tiles[11].unit=make_unit(b,d,0,90);
        FrontOrder order;
        order.sector=0;order.target=22;
        const auto v=compute_theater_visibility(b,d,0);
        const AiUnitRequest lead{21,{AiCategory::attack,AiCategory::tactical_move,AiCategory::wait}};
        case52=std::to_string(actors)+"_"+std::to_string(category)+"_"+std::to_string(strength)+"_"+std::to_string(round);
        for(mode52=14;mode52<15;++mode52){
            calls52=0;
            OepClusterDiagnostics di{};
            const auto next=plan_oep_tactical_action(b,d,tb.battle,0,tb.bounds,lead,&order,v,nullptr,&di);
            check(di.ran_oep && next && calls52==1,"missing matched decision");
            auto copy=tb;
            apply_plan(copy,d,0,*next);
            std::cout<<case52<<'\t'<<mode52<<'\t'<<int(next->kind)<<'\t'<<next->source<<'\t'
                     <<next->intermediate<<'\t'<<next->destination<<'\t'<<di.seed_hash<<'\t'
                     <<di.selected_rank<<'\t'<<di.reused_horizons<<'\n';
        }
    }
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
