"""Recreate the two offline #91 observers from the exact prior revision.

Run at the repo root. Compile the generated .cpp instead of the historical
ai_oep_tactics.cpp in a private observation target. Only mode 0 advances
the game. The other modes operate on the same immutable decision inputs.
"""
from pathlib import Path
import subprocess
import sys

if len(sys.argv) != 3 or sys.argv[1] not in ('screen', 'after'):
    raise SystemExit('usage: python diversity45-trace.py screen|after NEW_FILE.cpp')
baseline = '3e45c89b87a460daed729b2c4b8d1e9899411d3a:src/rules/ai_oep_tactics.cpp'
p = subprocess.check_output(['git', 'show', baseline]).decode('utf8').replace('\r\n', '\n')


def change(a, b):
    global p
    if p.count(a) != 1:
        raise ValueError(a)
    p = p.replace(a, b)


def before(a, b):
    change(a, b + '\n' + a)


def mid_patch(gate):
    change('''        if (g.has_ply2 || g.has_ply3 || reuse_deep(g)) return;''','''        if (g.has_ply2 || g.has_ply3) return false;
        if (reuse_deep(g)) return true;''')
    change('''        if (scores) scores->remember(evaluation_key(ctx, g, !propagate), g);
    };''','''        if (scores) scores->remember(evaluation_key(ctx, g, !propagate), g);
        return false;
    };''')
    change('        int eval_cnt = 0;','        int eval_cnt = 0, saved = 0;')
    change('            deepen(g);','            if (deepen(g)) ++saved;')
    before('        if (propagate) {','''        if (''' + gate + ''') {
            // Use only simulations saved on equivalent mid-round entries.
            // Keep other scores out of breeding so the original final pool
            // and its protective candidates stay available.
            for (int i = 0; i < pop_size && saved; ++i) {
                auto extra = pop[i];
                if (extra.has_ply2 || extra.has_ply3 || deepen(extra)) continue;
                --saved;
                if (better(extra, earlier)) earlier = extra;
            }
        }''')


def defer_patch(gate):
    before('    auto eval_unique_elites_flex =', '''    // Keep the original breeding pool and its mid-generation feedback.
    // Deferred alternatives compete only after all finalists have been scored.
    std::optional<decltype(pop)> deferred;
    int original_calls = 1; // greedy baseline
    int saved_mid = 0;
    const auto needs_reply = [](const OepGenome& g) { return !g.has_ply2 && !g.has_ply3; };''')
    before('            deepen(g);','            if (needs_reply(g)) ++original_calls;')
    before('        if (propagate) {','''        if (''' + gate + ''') {
            saved_mid = original_calls - scores->count;
            if (saved_mid > 0) deferred = pop;
        }''')
    before('        if (diverse_final) {','''        if (deferred)
            original_calls += static_cast<int>(std::count_if(finalists.begin(), finalists.begin() + fin_count,
                                                             needs_reply));''')
    before('        // Only the winner is consumed.', '''        if (deferred) {
            // A duplicate carried out of the middle round may also occupy
            // two final slots. Never spend the same saved reply twice.
            const int limit = std::min(original_calls, scores->count + saved_mid);
            for (int i = 0; i < pop_size && scores->count < limit; ++i) {
                auto& extra = (*deferred)[i];
                const int used = scores->count;
                deepen(extra);
                if (scores->count > used && extra.rank_key > earlier.rank_key) earlier = extra;
            }
        }''')


def observe():
    before('namespace ew4::rules {', r'''
#include <chrono>
#include <iostream>
#include <sstream>
#include <map>
#include <set>
#include <string>
#include <cstdlib>
namespace {
using namespace ew4::rules;
using namespace ew4::rules::oep_detail;
using Key=OepEvaluationKey;
using Group=std::set<Key>;
struct Bucket {
    int count=0;
    Group keys;
    void use(const Key& key) { ++count;keys.insert(key); }
};
struct Analysis {
    Bucket samples, deep, mid, pool, final, guard;
    std::map<Key, std::int64_t> values;
    std::vector<Key> full;
    std::vector<std::uint64_t> admits;
    std::vector<std::int64_t> ranks;
    std::uint64_t best=0;
    int extras=0;
    void cost(const ClusterContext& ctx,const OepGenome& g) {
        auto k=evaluation_key(ctx,g,true);
        deep.use(k);
        auto [it,ok]=values.emplace(k,g.rank_key);
        if (!ok && it->second!=g.rank_key) throw std::logic_error("Different ranks for one key");
    }
    void take(const ClusterContext& ctx,const OepGenome& g) {
        samples.use(evaluation_key(ctx,g,true));
        full.push_back(evaluation_key(ctx,g,false));
    }
    void pool_take(const ClusterContext& ctx,const OepGenome& g) {
        pool.use(evaluation_key(ctx,g,true));
        admits.push_back(g.signature);
        ranks.push_back(g.rank_key);
    }
    void final_take(const ClusterContext& ctx,const OepGenome& g,bool ordinary) {
        (ordinary?final:guard).use(evaluation_key(ctx,g,true));
    }
    Group finalists() const {
        Group x=final.keys;x.insert(guard.keys.begin(),guard.keys.end());return x;
    }
    bool keeps_scores(const Analysis& base) const {
        for(const auto& [key,rank]:base.values){
            auto f=values.find(key);
            if(f==values.end() || f->second!=rank)return false;
        }
        return true;
    }
    bool keeps_final(const Analysis& base) const {
        const auto a=finalists(), b=base.finalists();
        return std::includes(a.begin(),a.end(),b.begin(),b.end());
    }
};
thread_local int probe_mode=0;
thread_local Analysis* stats=nullptr;
}
''')
    change('std::optional<AiPlan> plan_oep_tactical_action(', 'static std::optional<AiPlan> inspect_oep(')
    change('    auto eval_ply1 = [&](OepGenome& g) {','    auto eval_ply1 = [&](OepGenome& g) {\n        stats->take(ctx,g);')
    before('        if (scores) scores->remember(evaluation_key(ctx, pop[0], !propagate), pop[0]);','        stats->cost(ctx,pop[0]);')
    before('        if (scores) scores->remember(evaluation_key(ctx, g, !propagate), g);','        stats->cost(ctx,g);')
    before('            if (better(g, earlier)) earlier = g;','            stats->mid.use(evaluation_key(ctx,g,true));')
    if '                --saved;' in p:
        before('                --saved;','                ++stats->extras;')
    before('        const int k_el =','        for(int i=0;i<pop_size;++i)stats->pool_take(ctx,pop[i]);')
    before('            deepen(fg);','            stats->final_take(ctx,fg,i<ordinary_finalists);')
    before('    const auto& surge = ctx.surge;', '    stats->best=best.signature;')
    before('} // namespace ew4::rules', r'''
std::optional<AiPlan> plan_oep_tactical_action(const CombatSnapshot& p, const CombatDefinitions& d,
    const BattleRulesContext& b, int country, AiSearchBounds bounds, const AiUnitRequest& lead,
    const FrontOrder* order, std::span<const std::uint8_t> vis, const TheaterBeliefState* belief,
    OepClusterDiagnostics* diag, const OepClusterConfig& cfg) {
    using Clock=std::chrono::steady_clock;
    static int seq=0;
    Analysis base;
    OepClusterDiagnostics origin{};
    std::optional<AiPlan> original;
    const auto prior=decision_observer;
    const auto sink=operator_counter;
    for (int mode:{0,1,3,5}) {
        Analysis other; OepClusterDiagnostics dd{};
        auto& t=mode ? other:base;auto& s=mode ? dd:origin;
        stats=&t;probe_mode=mode;
        if(mode){decision_observer=nullptr;operator_counter=nullptr;}
        auto a=Clock::now();
        const auto winner=inspect_oep(p,d,b,country,bounds,lead,order,vis,belief,&s,cfg);
        auto us=std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-a).count();
        stats=nullptr; decision_observer=prior;operator_counter=sink;
        if (mode==0) {
            if(diag)*diag=origin;
            original=winner;
            if(!origin.ran_oep)return original;
            ++seq;
        }
        const auto chosen=winner.value_or(AiPlan{});
        const auto k=t.finalists();
        const auto potential=base.finalists();
        int eligible=0;
        for(const auto& key:base.pool.keys)if(!potential.contains(key))++eligible;
        const bool pool_same=base.admits==t.admits && base.ranks==t.ranks;
        const bool draws_same=base.full==t.full;
        std::cerr<<"S\t"<<seq<<'\t'<<country<<'\t'<<lead.source<<'\t'<<mode
                 <<'\t'<<origin.cluster_friendly_count<<'\t'<<origin.cluster_enemy_count<<'\t'<<s.seed_hash
                 <<'\t'<<s.surge_seeds<<'\t'<<s.total_ply1_evals<<'\t'<<s.ply1_replays
                 <<'\t'<<s.total_ply2_evals<<'\t'<<s.total_ply3_evals<<'\t'<<s.reused_ply1
                 <<'\t'<<s.reused_horizons<<'\t'<<t.deep.count<<'\t'<<t.deep.keys.size()
                 <<'\t'<<t.mid.count<<'\t'<<t.mid.keys.size()<<'\t'<<t.extras
                 <<'\t'<<t.pool.count<<'\t'<<t.pool.keys.size()<<'\t'<<t.final.count<<'\t'<<t.final.keys.size()
                 <<'\t'<<t.guard.count<<'\t'<<t.guard.keys.size()<<'\t'<<k.size()<<'\t'<<eligible
                 <<'\t'<<pool_same<<'\t'<<draws_same<<'\t'<<t.keeps_scores(base)<<'\t'<<t.keeps_final(base)
                 <<'\t'<<s.selected_rank<<'\t'<<t.best<<'\t'<<(winner==original)<<'\t'<<chosen.source<<'\t'<<chosen.intermediate
                 <<'\t'<<chosen.destination<<'\t'<<(winner?int(chosen.kind):-1)<<'\t'<<us<<'\n';
    }
    return original;
}
''')

if sys.argv[1] == 'screen':
    mid_patch("probe_mode==5")
    gate = 5
else:
    defer_patch("probe_mode==7")
    gate = 7
change('const int reuse = definitions.ai_ablation.operator_trial.oep_reuse(country);',
       f'const int reuse = probe_mode=={gate}?3:probe_mode;')
observe()
if gate == 7:
    change('for (int mode:{0,1,3,5})', 'for (int mode:{0,7})')
    before('                if (scores->count > used && extra.rank_key > earlier.rank_key) earlier = extra;',
           '                if (scores->count > used) ++stats->extras;')
with Path(sys.argv[2]).open('x', encoding='utf8', newline='\n') as stream:
    stream.write(p)
