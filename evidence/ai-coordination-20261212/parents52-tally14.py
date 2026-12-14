"""Read-only observation on a single source file. Run twice for prior and repaired code.
Use at the repository root with destination.cpp and the path to ai_oep_tactics.cpp.
Compile the result and parents52-capture.cpp with OBSERVE_PARENTS.
"""
import sys
from pathlib import Path
p=Path(sys.argv[2]).read_text(encoding='utf8')
after='rank_oep_parents(' in p
def change(a,b):
 global p
 assert p.count(a)==1,a
 p=p.replace(a,b)
def before(a,body):
 change(a,body+'\n'+a)
before('namespace ew4::rules {',r'''
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <stdexcept>
int mode52=0;
std::string case52;
int calls52=0;
namespace {
using namespace ew4::rules;
using namespace ew4::rules::oep_detail;
struct Study52 {
    int exact=0, equivalent=0, stale=0, above=0, skipped=0, first=-1, changed=0;
    int mixonly=0, before_mid=0, used=0, loss=0, gain=0, cycles=0;
    std::set<OepEvaluationKey> all, paid, terminal;
    std::map<OepEvaluationKey,std::int64_t> seen;
    int obligations=0;
    void record(const ClusterContext& ctx,const OepGenome& g,OepIdentity id) {
        auto key=evaluation_key(ctx,g,id);
        auto ins=seen.emplace(key,g.rank_key);
        ++obligations;
        paid.insert(key);
        if(!ins.second && ins.first->second!=g.rank_key)throw std::runtime_error("alias conflict");
    }
};
} // local
''')
before('    const auto reuse_deep =',r'''
    Study52 exp52;
    OepClusterDiagnostics local52{};
    if(!diagnostics) diagnostics=&local52;
''')
before('    auto eval_ply1 =',r'''
    const auto save52=[&](const OepGenome& g){
        exp52.record(ctx,g,action_identity);
    };
''')
change('    auto eval_ply1 = [&](OepGenome& g) {','    auto eval_ply1 = [&](OepGenome& g) {\n        exp52.all.insert(evaluation_key(ctx,g,action_identity));')
before('        if (scores) scores->remember(evaluation_key(ctx, pop[0], reply_identity), pop[0]);','        save52(pop[0]);')
before('        if (scores) scores->remember(evaluation_key(ctx, g, reply_identity), g);','        save52(g);')
snapshot=r'''
        if (reclaim && scores && !flex_disabled && !complete_population) {
            const int m52=config.ply2_mid_gen;
            const bool later52=m52>=0 && gen>=m52 && config.ply2_mid_elite_count>0;
            auto ranked52=pop;
            // OVERLAY
            // Read only. Parent range is the first half. The elite segment is
            // inside that range. Report complete keys, not 64-bit hashes.
            auto test52=ranked52;
            using key52_t=OepEvaluationKey;
            std::set<key52_t> full52,sim52,active52,half52,exact52,stale52;
            std::map<key52_t,std::int64_t> full_ranks52,sim_ranks52;
            for(int a52=0;a52<pop_size;++a52) {
                const auto& z52=ranked52[a52];
                const auto f52=evaluation_key(ctx,z52,OepIdentity::genome);
                const auto k52=evaluation_key(ctx,z52,action_identity);
                auto ff52=full_ranks52.emplace(f52,z52.rank_key);
                auto aa52=sim_ranks52.emplace(k52,z52.rank_key);
                if(!ff52.second && ff52.first->second!=z52.rank_key)full52.insert(f52);
                if(!aa52.second && aa52.first->second!=z52.rank_key)sim52.insert(k52);
                if(a52<parent_pool){active52.insert(k52);exact52.insert(f52);}
                auto& alt52=test52[a52];
                if(scores->restore(k52,alt52) && alt52.rank_key!=z52.rank_key){
                    stale52.insert(k52);
                    if(a52<parent_pool)++exp52.above;
                    if(alt52.rank_key<z52.rank_key)++exp52.loss;
                    if(alt52.rank_key>z52.rank_key)++exp52.gain;
                }
            }
            std::sort(test52.begin(), test52.begin()+pop_size,better);
            for(int b52=0;b52<parent_pool;++b52)half52.insert(evaluation_key(ctx,test52[b52],action_identity));
            for(const auto& h52:half52)if(!active52.contains(h52))++exp52.skipped;
            if(!full52.empty() && exp52.first<0)exp52.first=gen;
            exp52.exact+=static_cast<int>(full52.size());
            exp52.equivalent+=static_cast<int>(sim52.size());
            exp52.stale+=static_cast<int>(stale52.size());
            if(!later52)exp52.before_mid+=static_cast<int>(full52.size());
            exp52.mixonly+=static_cast<int>(active52.size());
            exp52.used+=static_cast<int>(exact52.size());
            ++exp52.cycles;
        }
'''
if after:
 snapshot=snapshot.replace('// OVERLAY',r'''
            for(int j52=0;j52<pop_size;++j52) {
                ranked52[j52]=*parents[j52].genome;
                if(ranked52[j52].rank_key!=parents[j52].rank) ++exp52.changed;
                ranked52[j52].rank_key=parents[j52].rank;
            }''')
 snapshot=snapshot.replace('            for(int b52=0;', r'''
            {
                const auto count52=[&](const auto& pool52,int end52) {
                    std::set<OepEvaluationKey> keys52;
                    for (int j52=0;j52<end52;++j52) keys52.insert(evaluation_key(ctx,pool52[j52],action_identity));
                    return keys52.size();
                };
                const auto verify52=[&](int end52) {
                    const auto before52=count52(pop,end52), after52=count52(ranked52,end52);
                    if (after52<before52) throw std::logic_error("crowded original prefix");
                    std::clog<<'\t'<<before52<<'\t'<<count52(test52,end52)<<'\t'<<after52;
                };
                std::clog<<"coverage\t"<<case52<<'\t'<<calls52+1<<'\t'<<gen;
                verify52(elites);
                verify52(parent_pool);
                std::clog<<'\n';
            }
            for(int b52=0;''')
before('        for (int e = 0; e < elites; ++e) {',snapshot)
before('            deepen(fg);','            exp52.terminal.insert(evaluation_key(ctx,fg,action_identity));')
before('    const auto& surge = ctx.surge;',r'''
    const auto& d52=*diagnostics;
    const auto slot52=[&](int idx){return idx<0?-1:ctx.initial_state.tiles[idx].world_tile;};
    int src52=-1,dst52=-1,shot52=-1,alive52=0;
    for(int j52=0;j52<n_units;++j52){
        const auto uu52=best.order[j52];
        const auto& a52=ctx.actions[uu52][best.action_idx[uu52]];
        if(a52.kind==OepActionKind::wait)continue;
        ++alive52;
        if(src52<0){
            src52=slot52(ctx.initial_state.friendlies[uu52].tile_idx);
            dst52=slot52(a52.landing_idx);shot52=slot52(a52.target_idx);
        }
    }
    std::clog<<case52<<'\t'<<mode52<<'\t'<<++calls52<<'\t'<<country<<'\t'<<lead_request.source<<'\t'
       <<seed<<'\t'<<n_units<<'\t'<<ctx.initial_state.enemy_count<<'\t'<<d52.surge_seeds<<'\t'
       <<exp52.exact<<'\t'<<exp52.equivalent<<'\t'<<exp52.stale<<'\t'<<exp52.above<<'\t'<<exp52.skipped<<'\t'
       <<exp52.first<<'\t'<<exp52.before_mid<<'\t'<<exp52.loss<<'\t'<<exp52.gain<<'\t'<<exp52.changed<<'\t'
       <<exp52.mixonly<<'\t'<<exp52.used<<'\t'<<exp52.cycles<<'\t'<<exp52.all.size()<<'\t'
       <<d52.total_ply1_evals<<'\t'<<d52.ply1_replays<<'\t'<<d52.total_ply2_evals<<'\t'
       <<d52.total_ply3_evals<<'\t'<<exp52.obligations<<'\t'<<exp52.paid.size()<<'\t'<<exp52.terminal.size()<<'\t'
       <<best.signature<<'\t'<<best.ply1_score<<'\t'<<best.ply2_delta<<'\t'<<best.ply3_gain<<'\t'<<best.total_score
       <<'\t'<<best.rank_key<<'\t'<<src52<<'\t'<<dst52<<'\t'<<shot52<<'\t'<<alive52<<'\t';
    for(auto k52:exp52.paid){for(auto x52:k52){if(!x52)break;std::clog<<x52<<',';} std::clog<<'|';}
    std::clog<<'\t';
    for(auto k52:exp52.terminal){for(auto x52:k52){if(!x52)break;std::clog<<x52<<',';} std::clog<<'|';}
    std::clog<<'\t';
    for(auto k52:exp52.all){for(auto x52:k52){if(!x52)break;std::clog<<x52<<',';} std::clog<<'|';}
    std::clog<<'\n';
''')
with Path(sys.argv[1]).open('x',encoding='utf8',newline='\n')as f:f.write(p)
