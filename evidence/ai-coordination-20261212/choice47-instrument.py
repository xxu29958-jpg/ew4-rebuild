"""Emit the two-arm observer from the frozen #92 implementation.

Start at the repository root. Only the original handling of follow-ups
drives the game. The proposed decision cannot write to the observer.
"""
from pathlib import Path
import subprocess
import sys

revision = 'bea5a25eca2987f052f1d4b2c709bb0d0a1b6f67:src/rules/ai_oep_tactics.cpp'
p = subprocess.check_output(['git', 'show', revision]).decode('utf8').replace('\r\n', '\n')


def change(a, b):
    global p
    if p.count(a) != 1:
        raise ValueError(a)
    p = p.replace(a, b)


def before(a, b):
    change(a, b + '\n' + a)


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
thread_local int probe_mode=0;

using Key=OepEvaluationKey;
Key actions(const ClusterContext& ctx,OepGenome g) {
    for (int u=0; u<ctx.initial_state.friendly_count; ++u) {
        const auto& a=ctx.actions[u][g.action_idx[u]];
        const auto& b=ctx.blitz_options[u][g.blitz_idx[u]];
        if (a.kind==OepActionKind::move_only ||
            (b.kind==OepActionKind::attack_only && a.target_idx==b.dest_idx) ||
            (b.kind==OepActionKind::move_only && a.kind==OepActionKind::move_attack &&
             a.landing_idx!=ctx.initial_state.friendlies[u].tile_idx)) g.blitz_idx[u]=0;
    }
    return evaluation_key(ctx,g,OepIdentity::active_orders);
}
using Group=std::set<Key>;
struct Bucket {
    int count=0;
    Group keys;
    void use(const Key& key) { ++count;keys.insert(key); }
};
struct Analysis {
    Bucket samples, deep, mid, pool, final, guard;
    std::map<Key, std::array<std::int64_t, 8>> values;
    std::vector<Key> full;
    std::vector<std::uint64_t> admits;
    std::vector<std::int64_t> ranks;
    std::uint64_t best=0;
    int extras=0, added=0, skipped_move=0, with_choices=0, move_genes=0;
    void cost(const ClusterContext& ctx,const OepGenome& g) {
        auto k=actions(ctx,g);
        deep.use(k);
        const std::array<std::int64_t, 8> val{g.ply1_score, g.ply2_delta, g.ply3_gain, g.total_score,
                                             g.rank_key, g.potential_delta, g.has_ply2, g.has_ply3};
        auto [it,ok]=values.emplace(k,val);
        if (!ok && it->second!=val) throw std::logic_error("Different ranks for one key");
    }
    void take(const ClusterContext& ctx,const OepGenome& g) {
        for (int u=0; u<ctx.initial_state.friendly_count; ++u) {
            if(ctx.blitz_counts[u] > 1) with_choices=1;
            if(g.blitz_idx[u] && ctx.actions[u][g.action_idx[u]].kind==OepActionKind::move_only) ++move_genes;
        }
        samples.use(actions(ctx,g));
        full.push_back(evaluation_key(ctx,g,OepIdentity::genome));
    }
    void pool_take(const ClusterContext& ctx,const OepGenome& g) {
        pool.use(actions(ctx,g));
        admits.push_back(g.signature);
        ranks.push_back(g.rank_key);
    }
    void final_take(const ClusterContext& ctx,const OepGenome& g,bool ordinary) {
        (ordinary?final:guard).use(actions(ctx,g));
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

thread_local Analysis* stats=nullptr;
}
''')
    change('std::optional<AiPlan> plan_oep_tactical_action(', 'static std::optional<AiPlan> inspect_oep(')
    change('    auto eval_ply1 = [&](OepGenome& g) {','    auto eval_ply1 = [&](OepGenome& g) {\n        stats->take(ctx,g);')
    before('        if (scores) scores->remember(evaluation_key(ctx, pop[0], reply_identity), pop[0]);','        stats->cost(ctx,pop[0]);')
    before('        if (scores) scores->remember(evaluation_key(ctx, g, reply_identity), g);','        stats->cost(ctx,g);')
    before('            if (better(g, earlier)) earlier = g;','            stats->mid.use(actions(ctx,g));')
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
    for (int mode:{0,1}) {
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
        if (!s.ran_oep || s.seed_hash!=origin.seed_hash || s.cluster_friendly_count!=origin.cluster_friendly_count ||
            s.cluster_enemy_count!=origin.cluster_enemy_count || s.surge_seeds!=origin.surge_seeds ||
            s.ply1_replays+1!=t.deep.count) throw std::logic_error("Not a matched decision");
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
                 <<'\t'<<chosen.destination<<'\t'<<(winner?int(chosen.kind):-1)<<'\t'<<us
                 <<'\t'<<t.added<<'\t'<<t.skipped_move<<'\t'<<t.with_choices<<'\t'<<t.move_genes<<'\n';
    }
    return original;
}
''')


change('const bool merge_followups = reclaim &&', 'const bool merge_followups = probe_mode && reclaim &&')
before('            saved_mid -= std::min(merged_followups_mid, filled.added);',
       '            stats->added=filled.added; stats->skipped_move=merged_followups_mid;')
observe()
before('                if (scores->count > used && extra.rank_key > earlier.rank_key) earlier = extra;',
       '                if (scores->count > used) ++stats->extras;')
with Path(sys.argv[1]).open('x', encoding='utf8', newline='\n') as stream:
    stream.write(p)
