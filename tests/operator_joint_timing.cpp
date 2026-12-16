#include "operator_fixture.hpp"
#include "rules/ai_plan.hpp"
#include <chrono>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

// Complement the distributed 1,000-unit rejection load with an eligible three-role frontier.
static void measure(bool live) {
    using namespace operator_test;
    constexpr int w=216,h=108;
    Fixture f;
    auto& b=f.g.position;
    auto original=b.tiles;
    b.grid={w,h,false};
    b.tiles.assign(w*h,{});
    b.geographic_sectors.resize(w*h);
    f.g.bounds={0,0,w,h};
    if (!live) f.defs.ai_ablation.operator_trial={0,1};
    f.g.battle.round=8;
    f.g.battle.command_centers.clear();
    for(int id=2;id<12;++id) {
        auto& n=b.countries[id];
        n=b.countries.at(1); n.territory_order.clear();
        n.relationship_group=1+id%2; n.ai_controlled=true; n.name="observer"+std::to_string(id);
    }
    for(auto& [id,n]:b.countries) n.territory_order.clear();
    for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
        const int t=x+w*y;
        auto& c=b.tiles[t];
        c.active=true; c.terrain_id=0; c.movement_cost=2;
        b.geographic_sectors[t]=static_cast<std::uint8_t>(std::min(4,x/44)+5*std::min(3,y/27));
    }
    auto translate=[](int t) {return t%7+20+(t/7+10)*w;};
    for(int t:{3,9,15,16,17}) {
        const int idx=translate(t);
        b.tiles[idx]=original[t];
        b.countries.at(*original[t].country).territory_order.push_back(idx);
    }
    const int target=translate(17);
    f.g.battle.command_centers.push_back(target);
    for(int sector=1;sector<20;++sector) {
        const int t=std::min(w-1,21+(sector%5)*43)+w*(13+(sector/5)*26);
        auto city=original[17]; city.unit.reset(); city.country=2+(sector%10);
        b.tiles[t]=city; b.countries.at(*city.country).territory_order.push_back(t);
        f.g.battle.command_centers.push_back(t);
    }
    int placed=4,remembered=0;
    for(int t=50;placed<1000 && t<w*h;t+=21) {
        if(b.tiles[t].country || b.grid.distance(t,target)<12) continue;
        auto& cell=b.tiles[t];
        const int owner=2+placed%10;
        cell.country=owner; b.countries.at(owner).territory_order.push_back(t);
        auto u=*original[15].unit; u.identity=allocate_unit_identity(b);
        u.command_sector=b.geographic_sectors[t]; cell.unit=u;
        if(remembered<48 && owner%2 && u.command_sector>0) {
            b.countries.at(0).observed_contacts[u.identity]={owner,t,100,7-remembered%3};
            ++remembered;
        }
        ++placed;
    }
    expect(placed==1000 && remembered==48,"positive timing cohort");
#ifdef _WIN32
    expect(SetThreadAffinityMask(GetCurrentThread(),1)!=0,"CPU 0 affinity");
    SetPriorityClass(GetCurrentProcess(),ABOVE_NORMAL_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);
    THREAD_POWER_THROTTLING_STATE power{};
    power.Version=THREAD_POWER_THROTTLING_CURRENT_VERSION;
    power.ControlMask=THREAD_POWER_THROTTLING_EXECUTION_SPEED;
    SetThreadInformation(GetCurrentThread(),ThreadPowerThrottling,&power,sizeof(power));
#endif
    const CandidateDecision scope(0, live && candidate_theater_policy(b, f.g.battle, AiPolicy::enhanced));
    expect(CandidateDecision::active(0) == live, "Expected the real enhanced decision scope");
    JointSearchConfig cfg{}; cfg.max_node_budget=96;
    std::vector<double> samples;
    for(int k=-16;k<20;++k) {
        const auto t=std::chrono::steady_clock::now();
        auto trace=evaluate_theater_joint_tree(b,f.defs,f.g.battle,0,cfg);
        const double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
        expect(trace.chosen() && trace.expanded_nodes>5 && trace.nodes_evaluated<=cfg.max_node_budget,
               "Positive load must remain bounded");
        if (live) {
            expect(!trace.adjudication_mode.empty() && trace.adjudication_finalists>0,
                   "Live comparison must report a nonempty pool");
        } else {
            expect(trace.determinizations_used>5, "positive load tree expansion");
        }
        const auto surge=std::ranges::find_if(trace.candidates,[&](const JointCandidate& c) {
            return c.feasible && c.surge && c.surge->target==target && c.surge->vanguard==f.intent.vanguard &&
                   c.surge->reserve==f.intent.reserve && c.surge->prep==f.intent.prep;
        });
        expect(trace.surge_admitted && surge!=trace.candidates.end(),"positive U timing needs the actual three-role COA");
        if(k>=0) {
            samples.push_back(elapsed);
            std::cout<<"sample "<<k<<" "<<elapsed<<" admitted=1 visits="<<surge->nodes_evaluated
                     <<" live="<<live<<" mode="<<trace.adjudication_mode<<" width="<<trace.ordinary_shortlist_count
                     <<" finalists="<<trace.adjudication_finalists<<" charged="<<trace.nodes_evaluated
                     <<" determinizations="<<trace.determinizations_used<<" nodes="<<trace.expanded_nodes<<"\n";
        }
    }
    std::ranges::sort(samples);
    const double p95=samples[(samples.size()-1)*95/100];
    std::cout<<"U-admitted 216x108 units=1000 contacts=48 p95="<<p95<<"ms\n";
    expect(p95<15.0,"positive U latency gate");
}

int main() try {
    measure(false);
    if constexpr (ew4::rules::CandidateDecision::built) measure(true);
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
