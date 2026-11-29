#pragma once
#include "operator_fixture.hpp"
#include <cmath>

namespace operator_test {
struct TrialLeaf {
    OepGenome genome;
    LeafEndpoints end;
    int held1, held2, hp, losses;
    std::array<int,kMaxClusterFriendly> phi{};
};
inline TrialLeaf evaluate_trial(const ClusterContext& ctx,OepGenome genes,bool deep,int target) {
    LocalClusterState s1,s2;
    genes.ply1_score=simulate_ply1_genome(ctx,genes,s1).score;
    evaluate_flexible_horizon(ctx,genes,s1,deep,nullptr);
    s2=s1;
    int reply=genes.has_ply2 ? simulate_ply2_opponent_turn(ctx,s1,s2) : 0;
    const auto& f=ctx.root_potential;
    auto end=leaf_endpoints(f,s2,genes.has_ply2?2:1);
    int gain=genes.has_ply3 ? simulate_ply3_friendly_continuation(ctx,s2,&end) : 0;
    int base=genes.ply1_score+static_cast<int>(std::lround(.85*reply)+std::lround(.45*gain));
    expect(base==genes.total_score,"independent base reconstruction");
    TrialLeaf leaf{genes,end,s1.tiles[target].owner_side,s2.tiles[target].owner_side,0,0};
    std::int64_t difference=0;
    for(int u=0;u<f.slots;++u) {
        leaf.phi[u]=end.tile[u]<0?0:f.potential[end.tile[u]];
        leaf.hp+=s2.friendlies[u].strength;
        leaf.losses+=end.tile[u]<0;
        difference+=std::int64_t(f.lambda)*f.weights[u]*(leaf.phi[u]-f.potential[f.starts[u]]);
    }
    expect(difference==genes.potential_delta && genes.rank_key==std::int64_t(base)*1024*f.weight_sum+difference,
           "independent actual leaf key");
    return leaf;
}
inline void check_pair(const RootPotential& f,const TrialLeaf& a,const TrialLeaf& b) {
    std::int64_t envelope=0;
    for(int u=0;u<f.slots;++u)
        envelope+=std::int64_t(f.lambda)*f.weights[u]*std::abs(a.phi[u]-b.phi[u]);
    const int base=a.genome.total_score-b.genome.total_score;
    const auto scaled=std::int64_t(base)*1024*f.weight_sum;
    const auto difference=a.genome.rank_key-b.genome.rank_key;
    expect(std::abs(difference-scaled)<=envelope && envelope<=std::int64_t(f.lambda)*1024*f.weight_sum,
           "actual candidate-pair bound");
    if(std::abs(scaled)>envelope) expect((base>0)==(difference>0),"strict base dominance");
}
inline void actual_pairs() {
    Fixture f; auto& b=f.g.position;
    for (int t:{2,8,10,22,23}) {
        auto cell=b.tiles[15]; cell.unit->identity=allocate_unit_identity(b);
        b.tiles[t]=cell; b.countries.at(0).territory_order.push_back(t);
    }
    f.bind(); f.vis=compute_theater_visibility(b,f.defs,0);
    auto belief=build_theater_belief_state(b,f.defs,f.g.battle,0,f.vis);
    auto ctx=cluster(f,belief);
    auto& field=ctx.root_potential;
    expect(field.slots==8 && field.weight_sum>0,"eight actual root slots");
    field.weights={2,1,1,1,1,1,1,0}; field.weight_sum=8;
    std::vector<TrialLeaf> cases;
    SplitMix64 rng{135};
    int three=0,changed=0;
    for(int iter=0;iter<72;++iter) {
        auto genome=make_doctrinal_genome(ctx,1+iter%5,rng);
        std::rotate(genome.order.begin(),genome.order.begin()+iter%8,genome.order.end());
        genome.action_idx[iter%8]=static_cast<std::int8_t>((iter/8)%ctx.action_counts[iter%8]);
        genome.signature=compute_genome_signature(genome,8);
        auto leaf=evaluate_trial(ctx,genome,iter%4!=0,ctx.tile_map.find(17));
        three+=leaf.end.horizon==3;
        for(const auto& other:cases) {
            check_pair(field,leaf,other);
            changed+=leaf.phi!=other.phi;
        }
        cases.push_back(leaf);
    }
    expect(three>0 && changed>0,"different real leaves and H=3");
    std::cout<<"real_genomes=72 unordered_pairs=2556 roots=8 H3="<<three<<" different_endpoints="<<changed<<"\n";
}

inline void material_pairs() {
    Fixture f; f.bind(); auto& b=f.g.position;
    // Open three approaches to the city. An exposed battery can be reached by heavy cavalry.
    for(int t:{2,8,10,18,22,23,24}) {
        auto cell=b.tiles[9]; cell.country=0; b.tiles[t]=cell;
        b.countries.at(0).territory_order.push_back(t);
    }
    auto enemy=*b.tiles[17].unit;
    enemy.identity=allocate_unit_identity(b);
    enemy.definition_index=1; enemy.movement=6; enemy.strength=100;
    change_territory_owner(b,10,1); b.tiles[10].unit=enemy;
    f.defs.armies[1].minimum_attack=f.defs.armies[1].maximum_attack=19;
    f.defs.armies[1].movement=6;
    b.tiles[3].unit->strength=35;
    b.tiles[16].unit->strength=22;
    b.tiles[17].unit->strength=15;
    b.tiles[17].objective=1;
    b.tiles[17].construction->level=2;
    f.vis=compute_theater_visibility(b,f.defs,0);
    auto belief=build_theater_belief_state(b,f.defs,f.g.battle,0,f.vis);
    auto ctx=cluster(f,belief);
    const int t=ctx.tile_map.find(17);
    const auto& field=ctx.root_potential;
    const int n=ctx.initial_state.friendly_count;
    int art=-1,v=-1;
    for(int u=0;u<n;++u) {
        if(ctx.friendly_world_tiles[u]==3) art=u;
        if(ctx.friendly_world_tiles[u]==16) v=u;
    }
    expect(n==3 && art>=0 && v>=0 && field.weight_sum>0,"material fixture");
    std::array<std::int8_t,3> order{0,1,2};
    std::vector<TrialLeaf> cases;
    do {
        for(int a=0;a<ctx.action_counts[0];++a) for(int b1=0;b1<ctx.action_counts[1];++b1)
            for(int c=0;c<ctx.action_counts[2];++c) {
                OepGenome g{};
                std::copy(order.begin(),order.end(),g.order.begin());
                g.action_idx[0]=static_cast<std::int8_t>(a);
                g.action_idx[1]=static_cast<std::int8_t>(b1);
                g.action_idx[2]=static_cast<std::int8_t>(c);
                g.signature=compute_genome_signature(g,n);
                cases.push_back(evaluate_trial(ctx,g,true,t));
            }
    } while(std::ranges::next_permutation(order).found);
    bool free_loss=false,paid=false;
    int dead_art=0,dead_v=0,held=0;
    const TrialLeaf* safe=nullptr; const TrialLeaf* unpaid=nullptr; const TrialLeaf* sacrifice=nullptr;
    for(const auto& leaf:cases) {
        dead_art+=leaf.end.tile[art]<0; dead_v+=leaf.end.tile[v]<0; held+=leaf.held2==1;
        if(leaf.end.tile[art]>=0 && leaf.held2!=1 &&
           (!safe || leaf.genome.total_score>safe->genome.total_score)) safe=&leaf;
        if(leaf.end.tile[art]<0 && leaf.held2!=1 &&
           (!unpaid || leaf.genome.total_score<unpaid->genome.total_score)) unpaid=&leaf;
        if(leaf.end.tile[v]<0 && leaf.held2==1 &&
           (!sacrifice || leaf.genome.total_score>sacrifice->genome.total_score)) sacrifice=&leaf;
    }
    auto proves=[&](const TrialLeaf& best,const TrialLeaf& worse) {
        check_pair(field,best,worse);
        return best.genome.total_score-worse.genome.total_score>field.lambda && best.genome.rank_key>worse.genome.rank_key;
    };
    if(safe && unpaid) free_loss=proves(*safe,*unpaid);
    if(sacrifice) for(const auto& avoid:cases) {
        if(avoid.end.tile[v]>=0 && avoid.held2!=1 && proves(*sacrifice,avoid)) {paid=true;break;}
    }
    std::cout<<"material leaves="<<cases.size()<<" artillery_deaths="<<dead_art<<" vanguard_deaths="<<dead_v
             <<" held_after_reply="<<held<<" safe="<<(safe?safe->genome.total_score:0)
             <<" unpaid="<<(unpaid?unpaid->genome.total_score:0)<<" paid="<<(sacrifice?sacrifice->genome.total_score:0)
             <<" pair_results="<<free_loss<<paid<<"\n";
    expect(free_loss && paid,"unpaid battery vs actual paid vanguard sacrifice");
}
} // namespace operator_test
