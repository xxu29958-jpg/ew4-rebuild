#include "operator_fixture.hpp"

#include <chrono>
#include <iomanip>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
using namespace operator_test;
using Clock = std::chrono::steady_clock;
double ms(Clock::duration d) { return std::chrono::duration<double,std::milli>(d).count(); }

struct Cohort {
    Fixture f;
    std::vector<int> units;
    TheaterBeliefState belief;
    const CandidateDecision scope;
    explicit Cohort(bool live)
        : scope(0, live && candidate_theater_policy(f.g.position, f.g.battle, AiPolicy::enhanced)) {
        // Remove the isolated fixture's forced 11. The enhanced decision
        // must activate both operators through the normal policy.
        if (live) f.defs.ai_ablation.operator_trial = {};
        expect(CandidateDecision::active(0) == live, "Unexpected tactical decision scope");
        f.bind();
        auto& board=f.g.position;
        const auto original=board.tiles;
        board.grid={30,20,false};
        board.tiles.assign(600,{});
        board.geographic_sectors.assign(600,0);
        f.g.bounds={0,0,30,20};
        for(auto& cell:board.tiles) cell.active=false;
        for(auto& [country,nation]:board.countries) nation.territory_order.clear();
        const auto translate=[](int t,int y){return (t%7+22)+(t/7+y)*30;};
        auto put=[&](int t,CombatTileSnapshot cell) {
            board.countries.at(*cell.country).territory_order.push_back(t);
            board.tiles[t]=cell;
            if (cell.unit && *cell.country==0) units.push_back(t);
        };
        for(int y:{2,12}) for(int t:{3,9,15,16,17}) {
            auto cell=original[t];
            if(y==12 && cell.unit) cell.unit->identity=allocate_unit_identity(board);
            put(translate(t,y),cell);
        }
        const int target=translate(17,2);
        auto& nation=board.countries.at(0);
        nation.front.target=nation.front.reserve_city=target;
        nation.theater_directives.at(0).target=target;
        nation.observed_contacts.at(f.intent.defender).last_tile=target;
        f.g.battle.command_centers={target,translate(17,12)};
        for(int y=0;y<20;++y) for(int x=0;x<17;++x) {
            auto cell=original[9];
            if(y>=2 && y<=14 && (y-2)%4==0 && x>=1 && x<=11 && x%2) {
                cell.unit=original[15].unit;
                cell.unit->identity=allocate_unit_identity(board);
            }
            put(y*30+x,cell);
        }
        f.vis=compute_theater_visibility(board,f.defs,0);
        belief=build_theater_belief_state(board,f.defs,f.g.battle,0,f.vis);
        auto tiers=classify_unit_tiers(board,f.defs,0,f.g.bounds,&nation.front,f.vis,&belief);
        const auto pivotal=std::ranges::count(tiers,UnitAbstractionTier::pivotal,&UnitTierClassification::tier);
        const auto routine=std::ranges::count(tiers,UnitAbstractionTier::routine,&UnitTierClassification::tier);
        std::cout<<"cohort units="<<units.size()<<" pivotal="<<pivotal<<" routine="<<routine<<"\n";
        expect(units.size()==30 && pivotal==6 && routine==24,"active cohort tiers");
    }
    void call(int tile,const CombatDefinitions& defs,OepClusterDiagnostics* diagnostics=nullptr) const {
        const auto& b=f.g.position;
        (void)plan_oep_tactical_action(b,defs,f.g.battle,0,f.g.bounds,
            {tile,{AiCategory::wait,AiCategory::tactical_move,AiCategory::attack}},&b.countries.at(0).front,
            f.vis,&belief,diagnostics);
    }
    double sweep(const CombatDefinitions& defs,int times) const {
        const auto t=Clock::now();
        for(int i=0;i<times;++i) for(int tile:units) call(tile,defs);
        return ms(Clock::now()-t);
    }
};
double percentile(std::vector<double> v) {
    expect(!v.empty(),"empty latency sample");
    std::ranges::sort(v);
    return v[v.size()*95/100];
}
}
static void measure(bool live) {
#ifdef _WIN32
    expect(SetThreadAffinityMask(GetCurrentThread(),1)!=0,"CPU 0 affinity");
    SetPriorityClass(GetCurrentProcess(),ABOVE_NORMAL_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);
    THREAD_POWER_THROTTLING_STATE power{};
    power.Version=THREAD_POWER_THROTTLING_CURRENT_VERSION;
    power.ControlMask=THREAD_POWER_THROTTLING_EXECUTION_SPEED;
    SetThreadInformation(GetCurrentThread(),ThreadPowerThrottling,&power,sizeof(power));
#endif
    Cohort c(live);
    auto full=c.f.defs;
    full.ai_ablation.disable_asymmetric_abstraction=true;
    for(int w=0;w<40;++w) { c.sweep(c.f.defs,1); c.sweep(full,1); }
    std::array<double,7> ratios{};
    std::cout<<std::fixed<<std::setprecision(6);
    for(int k=0;k<7;++k) {
        double a,b;
        if(k%2) { b=c.sweep(full,3); a=c.sweep(c.f.defs,3); }
        else { a=c.sweep(c.f.defs,3); b=c.sweep(full,3); }
        ratios[k]=b/a;
        std::cout<<"pair "<<k<<" "<<a<<" "<<b<<" "<<ratios[k]<<"\n";
    }
    std::vector<double> all,pivotal;
    int fields=0,seeds=0,ply2=0,ply3=0;
    int reused_first=0, reused_horizons=0, seeded_reuse=0;
    for(int rep=0;rep<9;++rep) for(int tile:c.units) {
        OepClusterDiagnostics diag{};
        const auto t=Clock::now();
        c.call(tile,c.f.defs,&diag);
        const auto time=ms(Clock::now()-t);
        all.push_back(time);
        if(diag.ran_oep) pivotal.push_back(time);
        fields+=diag.wavefront_builds; seeds+=diag.surge_seeds;
        reused_first+=diag.reused_ply1;
        reused_horizons+=diag.reused_horizons;
        if (diag.surge_seeds && diag.reused_ply1) ++seeded_reuse;
        ply2+=diag.total_ply2_evals; ply3+=diag.total_ply3_evals;
        std::cout<<"sample "<<tile<<" "<<time<<" "<<diag.ran_oep<<" "<<diag.wavefront_builds<<" "<<diag.surge_seeds<<"\n";
    }
    std::ranges::sort(ratios);
    const auto p_all=percentile(all), p_pivot=percentile(pivotal);
    std::cout<<"G/U p95_all="<<p_all<<" p95_pivotal="<<p_pivot<<" speedup="<<ratios[3]
             <<" fields="<<fields<<" seeds="<<seeds<<" ply2="<<ply2<<" ply3="<<ply3<<"\n";
    std::cout<<"live="<<live<<" reused_first="<<reused_first<<" reused_horizons="<<reused_horizons
             <<" seeded_reuse="<<seeded_reuse<<"\n";
    if (live) {
        expect(reused_first > 0 && reused_horizons > 0 && seeded_reuse > 0,
               "Timing missed enhanced tactical score reuse on the active cohort");
    } else {
        expect(reused_first == 0 && reused_horizons == 0, "Legacy timing used enhanced tactical reuse");
    }
    expect(all.size()==270 && pivotal.size()==54 && fields>0 && seeds>0 && ply2>0 && ply3>0,"active G and U coverage");
    expect(ratios[3]>=2.0 && p_all<1.0 && p_pivot<1.0,"G/U performance gate");
}

int main() try {
    measure(false);
    if constexpr (ew4::rules::CandidateDecision::built) measure(true);
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
