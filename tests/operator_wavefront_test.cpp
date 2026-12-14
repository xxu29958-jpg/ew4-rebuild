#include "operator_genome_oracle.hpp"
#include "duel_record.hpp"

#include <cstdlib>
#include <new>
#ifdef _MSC_VER
#include <malloc.h>
#else
#include <stdlib.h>
#endif
#include <limits>
#include <cmath>

namespace { thread_local bool count_heap = false; thread_local int allocations = 0; }
void* operator new(std::size_t n) {
    if (count_heap) ++allocations;
    if (void* p = std::malloc(std::max<std::size_t>(n,1))) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void* operator new(std::size_t n, std::align_val_t align) {
    if (count_heap) ++allocations;
    const auto a=static_cast<std::size_t>(align);
#ifdef _MSC_VER
    void* p=_aligned_malloc(std::max<std::size_t>(1,n),a);
#else
    void* p=nullptr;
    if (::posix_memalign(&p, std::max(a, sizeof(void*)), std::max<std::size_t>(1,n)) != 0) p=nullptr;
#endif
    if (p) return p;
    throw std::bad_alloc();
}
void operator delete(void* p, std::align_val_t) noexcept {
#ifdef _MSC_VER
    _aligned_free(p);
#else
    std::free(p);
#endif
}
void operator delete(void* p,std::size_t,std::align_val_t a) noexcept { ::operator delete(p,a); }
void* operator new[](std::size_t n,std::align_val_t a) { return ::operator new(n,a); }
void operator delete[](void* p,std::align_val_t a) noexcept { ::operator delete(p,a); }
void operator delete[](void* p,std::size_t,std::align_val_t a) noexcept { ::operator delete(p,a); }

namespace {
using namespace operator_test;
void directed() {
    LocalClusterState s;
    s.tile_count=96;
    WaveEdges edges{};
    auto edge=[&](int x,int y,int incoming,int march,int defense,int entropy) {
        s.tiles[y].nbr[incoming]=static_cast<std::int8_t>(x);
        edges[y][incoming]={static_cast<std::uint8_t>(march),static_cast<std::uint8_t>(defense),
                            static_cast<std::uint8_t>(entropy)};
    };
    for (int x=0;x<94;++x) {
        edge(x,x+1,3,16,8,4);
        edge(x+1,x,0,1+(x%5),x%4,x%3);
        s.tiles[x].world_tile=x;
    }
    edge(2,0,1,2,0,1); edge(0,2,4,5,2,4);
    for (int bad : {-1,96,std::numeric_limits<int>::max()}) {
        RootPotential invalid{};
        reverse_wavefront(s,edges,bad,invalid);
        expect(invalid.weight_sum==0 && std::ranges::all_of(invalid.potential,[](int p){return p==0;}),"invalid target");
    }
    for (int target : {0,2,94}) {
        RootPotential f;
        reverse_wavefront(s,edges,target,f);
        std::array<int,96> dist;
        dist.fill(100000); dist[target]=0;
        for(int pass=0;pass<95;++pass) for(int y=0;y<96;++y) for(int k=0;k<6;++k) {
            const int x=s.tiles[y].nbr[k]; if(x<0) continue;
            const auto c=edges[y][k];
            dist[x]=std::min(dist[x],dist[y]+c.march+c.defense+c.entropy);
        }
        for(int x=0;x<96;++x) {
            expect(f.nodes[x].distance==(dist[x]==100000 ? -1 : dist[x]),"Bellman-Ford distance");
            expect(f.potential[x]==std::max(0,1024-4*dist[x]),"saturated potential");
            if (dist[x]<100000) expect(dist[x]==f.nodes[x].march+f.nodes[x].defense+f.nodes[x].entropy,"path costs");
        }
    }
    expect(wavefront_lambda(-1)==0 && wavefront_lambda(std::numeric_limits<float>::infinity())==0 &&
        wavefront_lambda(std::numeric_limits<float>::quiet_NaN())==0 && wavefront_lambda(1000)==8,"lambda bounds");
    Fixture f; f.bind();
    auto& board=f.g.position;
    auto belief=build_theater_belief_state(board,f.defs,f.g.battle,0,f.vis);
    auto ctx=cluster(f,belief);
    expect(ctx.root_potential.weight_sum>=2 && ctx.root_potential.lambda==6,"active field");
    const auto fresh=[&] {
        ctx.root_potential={};
        build_root_potential(ctx,board,f.defs,1,&board.countries.at(0).front,f.vis,&belief);
        return ctx.root_potential;
    };
    const int a=ctx.tile_map.find(16), t=ctx.tile_map.find(17);
    const auto base=fresh();
    expect(base.nodes[a].march==8 && base.nodes[a].defense==2 && base.nodes[a].entropy==0,"visible defense cost");
    f.vis[17]=0;
    auto& posterior=belief.tile_beliefs[17];
    posterior.expected_strength=100; posterior.presence_prob_permille=125; posterior.entropy_milli=251;
    auto dark=fresh();
    expect(dark.nodes[t].knowledge==FieldKnowledge::posterior && dark.nodes[a].defense==4 &&
           dark.nodes[a].entropy==2,"unconditional posterior moments");
    posterior.expected_strength=std::numeric_limits<int>::max(); posterior.entropy_milli=std::numeric_limits<int>::max();
    expect(fresh().nodes[a].defense==8 && fresh().nodes[a].entropy==4,"extreme posterior");
    belief.tile_beliefs.clear();
    expect(fresh().nodes[t].knowledge==FieldKnowledge::prior_only,"missing posterior");
    f.vis[17]=1;
    board.tiles[17].river_edges=63;
    // Rebuild the immutable root geometry after changing the board.
    auto river=cluster(f,belief);
    expect(river.root_potential.nodes[river.tile_map.find(16)].march==16,"unbridged river");
    board.tiles[17].bridge_edges[2]=63;
    board.tiles[17].installation=0; board.tiles[17].installation_durability=70;
    f.defs.terrain_movement[0]=std::numeric_limits<int>::max();
    expect(fresh().nodes[a].march==16,"saturated terrain plus fort");
    f.defs.terrain_movement[0]=std::numeric_limits<int>::min();
    expect(fresh().weight_sum==0,"blocked extreme edge");
    belief.round=2;
    expect(!fresh().weight_sum,"stale belief");
    belief.round=1;
    f.defs.terrain_movement[0]=2;
    const auto front=board.countries.at(0).front;
    board.countries.at(0).front.target=30;
    expect(!fresh().weight_sum,"retarget outside root");
    board.countries.at(0).front=front;
    board.countries.at(0).front.mission=FrontMission::defend;
    expect(!fresh().weight_sum,"non-advance directive");
}
RootPotential sample() {
    RootPotential f;
    f.slots=8; f.weight_sum=8; f.lambda=6;
    f.starts.fill(0); f.weights={2,1,1,1,1,1,1,0};
    f.potential[0]=512; f.potential[1]=1024; f.potential[2]=0;
    return f;
}
void scores() {
    actual_pairs();
    const auto f=sample();
    LeafEndpoints a{{1,-1,1,1,1,1,1,1},3}, b{{-1,1,2,2,2,2,2,1},1};
    const auto na=potential_numerator(f,a), nb=potential_numerator(f,b);
    expect(na==18432 && nb==-18432 && na-nb==36864 && na-nb<=6*8192,"eight-slot rational bound");
    expect(wavefront_key(f,0,na)<wavefront_key(f,7,nb) && wavefront_key(f,0,na)>wavefront_key(f,4,nb),"flip bounds");
    RootPotential three=f; three.slots=3; three.weight_sum=4;
    const std::array<std::int8_t,4> states{-1,2,0,1};
    for(int x=0;x<64;++x) for(int y=0;y<64;++y) {
        int pair_bound=0, exact=0;
        for(int u=0;u<3;++u) {
            a.tile[u]=states[(x>>(2*u))&3]; b.tile[u]=states[(y>>(2*u))&3];
            const int val[]={0,0,512,1024};
            int delta=val[(x>>(2*u))&3]-val[(y>>(2*u))&3];
            exact+=6*(u==0?2:1)*delta;
            pair_bound+=6*(u==0?2:1)*std::abs(delta);
        }
        auto delta=potential_numerator(three,a)-potential_numerator(three,b);
        expect(delta==exact && std::abs(delta)<=pair_bound && pair_bound<=6*4096,"exhaustive pair");
    }
    std::cout<<"slots=8 scores=+2.25,-2.25 difference=4.5 bound=6 ordered_pairs=4096\n";
}
void depth() {
    auto f=sample();
    LeafEndpoints leaf{};
    for(int h : {1,2,3}) {
        leaf.horizon=h;
        expect(potential_numerator(f,leaf)==0,"closed walk");
        leaf.tile[0]=-1;
        expect(potential_numerator(f,leaf)==-6144,"dead slot");
        leaf.tile[0]=0;
    }
    for(const auto& walk:std::vector<std::vector<int>>{{0},{0,0},{0,1,0},{0,2,1,0},{0,1,2,1,0,2,0}}) {
        auto path_field=f;
        std::int64_t sum=0;
        for(std::size_t step=1;step<walk.size();++step) {
            path_field.starts[0]=static_cast<std::int8_t>(walk[step-1]);
            leaf.tile[0]=static_cast<std::int8_t>(walk[step]);
            sum+=potential_numerator(path_field,leaf);
        }
        expect(sum==0 && potential_numerator(f,leaf)==0,"closed walks telescope across intermediate gains");
    }
    const int negative_closed=10*(100-81), depth_bias=10*(900-729);
    expect(negative_closed==190 && depth_bias==1710,"discounted controls");
    Fixture board; board.bind();
    auto belief=build_theater_belief_state(board.g.position,board.defs,board.g.battle,0,board.vis);
    auto ctx=cluster(board,belief);
    auto g=make_baseline_greedy_genome(ctx);
    LocalClusterState s1,s2;
    g.ply1_score=simulate_ply1_genome(ctx,g,s1).score;
    evaluate_flexible_horizon(ctx,g,s1,false,nullptr);
    auto endpoints=leaf_endpoints(ctx.root_potential,s1,1);
    expect(g.rank_key==wavefront_key(ctx.root_potential,g.ply1_score,potential_numerator(ctx.root_potential,endpoints)),"short horizon");
    evaluate_flexible_horizon(ctx,g,s1,true,nullptr);
    s2=s1;
    if (g.has_ply2) (void)simulate_ply2_opponent_turn(ctx,s1,s2);
    endpoints=leaf_endpoints(ctx.root_potential,s2,g.has_ply2?2:1);
    if (g.has_ply3) (void)simulate_ply3_friendly_continuation(ctx,s2,&endpoints);
    expect(g.potential_delta==potential_numerator(ctx.root_potential,endpoints),"last actual horizon");
    OepContinuation prior;
    OepClusterDiagnostics spent{};
    auto same=g;
    evaluate_flexible_horizon(ctx,same,s1,true,&spent,&prior);
    expect(!prior.reused() && same.rank_key==g.rank_key,"first evaluation paid");
    const auto charges=spent;
    same.ply1_score-=6;
    evaluate_flexible_horizon(ctx,same,s1,true,&spent,&prior);
    expect(prior.reused() && spent.reused_horizons==1 &&
           spent.total_ply2_evals==charges.total_ply2_evals && spent.total_ply3_evals==charges.total_ply3_evals,
           "one settled position requires only one extension");
    expect(same.ply2_delta==g.ply2_delta && same.ply3_gain==g.ply3_gain &&
           same.has_ply2==g.has_ply2 && same.has_ply3==g.has_ply3 &&
           same.total_score==g.total_score-6 && same.potential_delta==g.potential_delta &&
           same.rank_key==wavefront_key(ctx.root_potential,same.total_score,g.potential_delta),
           "different first cost keeps the exact endpoint and its own rank");
    auto changed=s1;
    changed.tiles[0].installation_durability^=1;
    evaluate_flexible_horizon(ctx,same,changed,true,&spent,&prior);
    expect(!prior.reused(),"one changed terrain value cannot share a reply");
    changed.friendlies[0].attack_blocked=!changed.friendlies[0].attack_blocked;
    evaluate_flexible_horizon(ctx,same,changed,true,&spent,&prior);
    expect(!prior.reused(),"one changed action right cannot share a reply");
    auto moving=changed;
    moving.enemies[0].morale_situation^=1;
    expect(!(moving==changed),"different morale pressure produces a distinct state");
    evaluate_flexible_horizon(ctx,g,s1,false,nullptr);
    expect(!g.has_ply2 && !g.has_ply3 && g.potential_delta==potential_numerator(ctx.root_potential,
        leaf_endpoints(ctx.root_potential,s1,1)),"re-evaluation replaces the former depth");
    auto dead=s2;
    for(int k=0;k<dead.friendly_count;++k) dead.friendlies[k].alive=false;
    dead.spent_friendly_count=0;
    expect(simulate_ply3_friendly_continuation(ctx,dead,&endpoints)==0 && endpoints.horizon==3 &&
           endpoints.tile[0]==-1,"zero gain still writes s3");
    std::cout<<"discount_controls=190/100,1710/1000 exact_closed=0\n";
}
void material() {
    material_pairs();
    const auto f=sample(); const std::int64_t swing=6*8192;
    expect(wavefront_key(f,-14,swing)<wavefront_key(f,0,0),"unpaid exposure");
    const int kill=96+18+55;
    const int loss=static_cast<int>(std::lround(0.85*std::lround(-80*1.35*1.35-kill)));
    expect(loss==-268 && wavefront_key(f,loss,swing)<0,"unpaid artillery loss");
    expect(wavefront_key(f,-14+10,swing)>0,"paid sacrifice may rank first");
}
void heap() {
    Fixture board; board.bind();
    auto belief=build_theater_belief_state(board.g.position,board.defs,board.g.battle,0,board.vis);
    auto ctx=cluster(board,belief);
    auto g=make_baseline_greedy_genome(ctx);
    expect(ctx.root_potential.weight_sum>0 && make_surge_seed(ctx,g),"G and U must both be active");
    LocalClusterState s1,s2; LeafEndpoints end;
    std::array<int,4> counts{};
    count_heap=true;
    void* positive=::operator new(17);
    ::operator delete(positive);
    const int control=allocations;
    allocations=0;
    g.ply1_score=simulate_ply1_genome(ctx,g,s1).score;
    counts[0]=allocations; allocations=0;
    (void)simulate_ply2_opponent_turn(ctx,s1,s2);
    counts[1]=allocations; allocations=0;
    (void)simulate_ply3_friendly_continuation(ctx,s2,&end);
    counts[2]=allocations; allocations=0;
    rank_wavefront_leaf(ctx.root_potential,g,end); counts[3]=allocations;
    count_heap=false;
    expect(control==1 && counts==std::array<int,4>{},"operator rollout allocated");
    std::cout<<"G/U active, allocation control=1 ply1/ply2/ply3/key=0/0/0/0 sizeof(context)="<<sizeof(ctx)
             <<" sizeof(state)="<<sizeof(s1)<<" sizeof(field)="<<sizeof(ctx.root_potential)<<"\n";
}
void zero_lambda() {
    for(unsigned u : {0U,1U}) {
        Fixture f; f.bind();
        const auto& b=f.g.position;
        auto belief=build_theater_belief_state(b,f.defs,f.g.battle,0,f.vis);
        const auto& order=b.countries.at(0).front;
        OepClusterDiagnostics d0,d1;
        const AiUnitRequest req{16,{AiCategory::attack}};
        f.defs.ai_ablation.operator_trial={0,u};
        auto off=plan_oep_tactical_action(b,f.defs,f.g.battle,0,f.g.bounds,req,&order,f.vis,&belief,&d0);
        f.defs.ai_ablation.operator_trial={0,u|2U,true};
        auto on=plan_oep_tactical_action(b,f.defs,f.g.battle,0,f.g.bounds,req,&order,f.vis,&belief,&d1);
        expect(off==on && d0==d1 && d0.ran_oep && !d1.wavefront_builds,"lambda=0 bypass");
    }
    OperatorTrial base{};
    base.seat = 3;
    base.select_admitted_seed = base.zero_wavefront_weight = base.surge_expand_targets = true;
    {
        const CandidateDecision production(2, true);
        expect(base.use_wavefront(2) == CandidateDecision::built && base.surge(2) == CandidateDecision::built &&
               !base.select_fixture_seed(2) && !base.surge_expand(2), "another seat inherited trial-only settings");
        {
            const CandidateDecision same(3, true);
            expect(base.effective(3) == (CandidateDecision::built ? 3U : 0U) && !base.effective(2),
                   "an unrelated seat experiment suppressed the enhanced profile");
        }
        expect(base.surge(2) == CandidateDecision::built, "nested seat leaked");
    }
    expect(!base.effective(2), "candidate leaked outside enhanced scope");
    for (const char* mask: {"00","10","01","11"}) {
        CombatDefinitions d;
        tools::apply_balance_trial(d,std::string("seat-v35-operators=4:")+mask);
        const auto& op = d.ai_ablation.operator_trial;
        expect(d.ai_ablation.only_country==-1 && !op.effective(3),"scope");
        const CandidateDecision local(4, true);
        expect(op.effective(4) == (mask[0] == '1' ? 2U : 0U) + (mask[1] == '1' ? 1U : 0U),
               "including 00, an explicit operator mask must win on its seat");
        const CandidateDecision other(3, true);
        expect(op.effective(3) == (CandidateDecision::built ? 3U : 0U), "mask leaked to another country");
    }
    for (const char* config: {"seat-v35-operators=0:1","seat-v35-operators=0:12","seat-v35-operators=0:00;seat-v35-operators=1:00",
                              "seat-v35-operators=0:01;seat-ablate-dbn=1","seat-ablate-dbn=1;seat-v35-operators=0:01"}) {
        bool failed=false; CombatDefinitions d;
        try { tools::apply_balance_trial(d,config); } catch (const std::invalid_argument&) { failed=true; }
        expect(failed,"invalid or conflicting mask accepted");
    }
}
}
int main(int argc,char** argv) try {
    if (argc!=2) return 2;
    const std::string_view test=argv[1];
    if(test=="g_directed_field_and_bounds") directed();
    else if(test=="g_closed_walk_and_depth") depth();
    else if(test=="g_candidate_pair_dominance") scores();
    else if(test=="g_material_vs_paid_sacrifice") material();
    else if(test=="zero_heap_in_operator_rollout") heap();
    else if(test=="zero_lambda") zero_lambda();
    else return 2;
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
