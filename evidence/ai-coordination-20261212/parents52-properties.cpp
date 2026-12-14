// Exercise all supported sizes, all elite widths, ties, no feedback,
// beneficial and adverse feedback. No game inputs, assets or live random.
#include "rules/ai_oep_internal.hpp"
#include <iostream>
#include <stdexcept>
#include <bit>
using namespace ew4::rules::oep_detail;
void require(bool ok,const char* error){if(!ok)throw std::logic_error(error);}
int main()try {
    ClusterContext ctx{};
    ctx.initial_state.friendly_count=3;
    for(int i=1;i<12;++i)ctx.actions[0][i].kind=OepActionKind::move_only;
    const auto identity=OepIdentity::simulation;
    std::uint32_t state=0xe351f1ab;
    auto next=[&](int n){state=state*UINT32_C(1664525)+UINT32_C(1013904223);return int((state>>8)%n);};
    auto key=[](const OepGenome& g){return unsigned(1)<<g.action_idx[0];};
    auto cmp=[](const OepGenome& a,const OepGenome& b){
        if(a.rank_key!=b.rank_key)return a.rank_key>b.rank_key;
        if(a.ply1_score!=b.ply1_score)return a.ply1_score>b.ply1_score;
        return a.signature<b.signature;
    };
    int cases=0,improved=0,worse=0,protected_prefixes=0,unchanged=0;
    for(int n=4;n<=24;++n)for(int e=1;e<=n/2;++e)for(int run=0;run<160;++run){
        const int half=n/2;
        OepEvaluationCache cache{};
        std::array<OepGenome,12> options{};
        std::array<bool,12> known{};
        const int kinds=1+next(12);
        for(int i=0;i<kinds;++i){
            auto& g=options[i];
            g.action_idx[0]=static_cast<std::int8_t>(i);
            g.order={0,1,2};g.ply1_score=next(8)-4;
            known[i]=run%6!=0 && next(3)!=0;
            g.rank_key=g.ply1_score+(known[i]?next(11)-5:0);
            g.has_ply2=known[i];
            if(known[i])cache.remember(evaluation_key(ctx,g,identity),g);
        }
        std::array<OepGenome,24> genomes{};
        auto pop=std::span(genomes).first(n);
        for(int i=0;i<n;++i){
            auto& g=pop[i];g=options[next(kinds)];
            if(next(3)!=0){g.rank_key=g.ply1_score;g.has_ply2=false;}
            if(next(2)!=0)g.order={1,2,0};
            if(g.action_idx[0]!=0)g.blitz_idx[0]=static_cast<std::int8_t>(next(3));
            g.signature=i+1;
        }
        std::sort(pop.begin(),pop.end(),cmp);
        std::array<OepParent,24> result{};
        rank_oep_parents(ctx,pop,run%6==0?nullptr:&cache,identity,result,e,half);
        auto cmp_parent=[&](const OepParent& a,const OepParent& b){
            if(a.rank!=b.rank)return a.rank>b.rank;
            if(a.genome->ply1_score!=b.genome->ply1_score)return a.genome->ply1_score>b.genome->ply1_score;
            if((a.rank>a.genome->rank_key)!=(b.rank>b.genome->rank_key))return a.rank<=a.genome->rank_key;
            return a.genome->signature<b.genome->signature;
        };
        unsigned was=0,now=0,taken=0;
        int d_e=0,d_half=0;
        bool changed=false;
        for(int i=0;i<n;++i){
            const auto& g=pop[i];
            const auto& r=result[i];
            const auto expected=options[r.genome->action_idx[0]].rank_key;
            require(r.rank==expected,"rank disagrees with the canonical response");
            improved+=int(r.rank>r.genome->rank_key);
            worse+=int(r.rank<r.genome->rank_key);
            changed|=r.rank!=r.genome->rank_key;
            const auto bit=unsigned(1)<<(r.genome-pop.data());
            require((taken&bit)==0,"double booking");
            taken|=bit;
            was|=key(g);now|=key(*r.genome);
            if(i+1==e)d_e=std::popcount(was);
            if(i+1==half)d_half=std::popcount(was);
            if(i+1==e || i+1==half)
                require(std::popcount(now)>=std::popcount(was),"reduced action coverage");
        }
        now=0;
        for(int i=0;i<n;++i){
            if(!changed)require(result[i].genome==&pop[i],"unexpected permutation");
            bool protected_seat=false;
            for(int j=i+1;j<n;++j)if(cmp_parent(result[j],result[i])){
                // Could this higher-ranked choice have occupied this position
                // while still meeting BOTH existing distinct counts?
                const int used=std::popcount(now|key(*result[j].genome));
                const bool possible=(i>=e || used+e-i-1>=d_e) && (i>=half || used+half-i-1>=d_half);
                require(!possible,"unnecessary displacement");
                protected_seat=true;
            }
            now|=key(*result[i].genome);
            protected_prefixes+=int(protected_seat);
        }
        ++cases;unchanged+=int(!changed);
    }
    std::cout<<"cases\tno_rank_change\tpromotions\tdemotions\tnecessary_reorders\n"
             <<cases<<'\t'<<unchanged<<'\t'<<improved<<'\t'<<worse<<'\t'<<protected_prefixes<<'\n';
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
