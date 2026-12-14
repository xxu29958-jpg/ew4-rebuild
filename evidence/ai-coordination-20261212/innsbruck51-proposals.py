"""Generate a local observer for four private checkpoints. No edits to release sources.
python innsbruck51-proposals.py src/rules/ai_oep_tactics.cpp trace.cpp
Link trace.cpp and directive44-choice.cpp with the matching runtime and definitions.
Save stdout as the unmodified choice trace and stderr as the stages table.
"""
from pathlib import Path
import sys

src=Path(sys.argv[1]).read_text(encoding="utf8")
def add(marker, insertion, before=True):
    global src
    assert src.count(marker)==1, marker
    src=src.replace(marker,insertion+marker if before else marker+insertion)

add("namespace ew4::rules {", "#include <iostream>\n\n")
add("    const int baseline_total_score",r'''
    int sample_pass = 0;
    const auto tile51 = [&](int t) { return t<0 ? -1 : ctx.initial_state.tiles[t].world_tile; };
    std::clog << "seed\tstage\tpass\tslot\tsig\tply1\tply2\tply3\ttotal\trank\thas2\thas3"
                 "\tsequence\torders\tfoes_after_first\tours_after_reply\n";
    const auto log51 = [&](const OepGenome& item, const char* stage51, int index51,
                           const LocalClusterState* a51=nullptr, const LocalClusterState* b51=nullptr) {
        std::clog << seed << '\t' << stage51 << '\t' << sample_pass << '\t' << index51 << '\t'
                  << item.signature << '\t' << item.ply1_score << '\t' << item.ply2_delta << '\t'
                  << item.ply3_gain << '\t' << item.total_score << '\t' << item.rank_key << '\t'
                  << item.has_ply2 << '\t' << item.has_ply3 << '\t';
        for (int k=0;k<n_units;++k) {
            const int u51=item.order[k];
            if(k)std::clog << ',';
            std::clog << tile51(ctx.initial_state.friendlies[u51].tile_idx)
                      << '/' << int(item.action_idx[u51]) << '/' << int(item.blitz_idx[u51]);
        }
        std::clog << '\t';
        bool first51=true;
        for (int k=0;k<n_units;++k) {
            const int u51=item.order[k];
            const auto& act51=ctx.actions[u51][item.action_idx[u51]];
            if(act51.kind==OepActionKind::wait)continue;
            if(!first51)std::clog << ',';
            first51=false;
            const int start51=ctx.initial_state.friendlies[u51].tile_idx;
            std::clog << tile51(start51) << '/' << tile51(act51.landing_idx)
                      << '/' << tile51(act51.target_idx) << '/';
            const auto& next51=ctx.blitz_options[u51][item.blitz_idx[u51]];
            if (!item.blitz_idx[u51] || !blitz_can_change_rollout(act51,next51,start51)) std::clog << '-';
            else std::clog << (next51.kind==OepActionKind::attack_only?'a':'m') << tile51(next51.dest_idx);
        }
        if(first51) std::clog << '-';
        std::clog << '\t';
        if(a51) {
            for(int k=0;k<a51->enemy_count;++k) {
                const auto& init51=ctx.initial_state.enemies[k];
                const auto& unit51=a51->enemies[k];
                if(k)std::clog << ',';
                std::clog << tile51(init51.tile_idx) << '/' << init51.strength << '/' << (unit51.alive ? unit51.strength:0);
            }
        } else std::clog << '-';
        std::clog << '\t';
        if(a51 && b51) {
            const auto piece51=[&](const SimUnit& from51,const SimUnit& first_move51,const SimUnit& answer51) {
                std::clog << tile51(from51.tile_idx) << '/' << tile51(first_move51.tile_idx) << '/'
                          << from51.strength << '/' << (first_move51.alive?first_move51.strength:0)
                          << '/' << (answer51.alive?answer51.strength:0);
            };
            for(int k=0;k<b51->friendly_count;++k) {
                if(k)std::clog << ',';
                piece51(ctx.initial_state.friendlies[k],a51->friendlies[k],b51->friendlies[k]);
            }
            for(int k=0;k<b51->spent_friendly_count;++k) {
                std::clog << ',';
                piece51(ctx.initial_state.spent_friendlies[k],a51->spent_friendlies[k],b51->spent_friendlies[k]);
            }
        } else std::clog << '-';
        std::clog << '\n';
    };
    log51(pop[0],"greedy",0);
''')
add("        std::sort(pop.begin(), pop.begin() + count, better);", r'''
        for (int k=0;k<count;++k) log51(pop[k],"pool",k);
        ++sample_pass;
''')
add("            if (better(g, earlier))", '            log51(g,"middle",i);\n')
add("            deepen(fg);", '\n            log51(fg,"final",i);', False)
add("                if (scores->count > used && extra.rank_key", '                if (scores->count > used) log51(extra,"deferred",i);\n')
add("    const auto& surge = ctx.surge;", r'''
    log51(earlier,"earlier",0);
    log51(best,"selected",0);
    // No evaluation touches the population, diagnostics, selection, or random stream.
    // Each starts from the same visible local state, with the same response policy.
    const auto study51 = [&](OepGenome test51, const char* label51, int ix51) {
        LocalClusterState first_s51{};
        test51.signature=compute_genome_signature(test51,n_units);
        test51.ply1_score=simulate_ply1_genome(ctx,test51,first_s51).score;
        evaluate_flexible_horizon(ctx,test51,first_s51,!flex_disabled,nullptr);
        auto response_s51=first_s51;
        if(test51.has_ply2)(void)simulate_ply2_opponent_turn(ctx,first_s51,response_s51);
        log51(test51,label51,ix51,&first_s51,&response_s51);
    };
    study51(best,"reprice",0);
    for(int mask51=0;mask51<4;++mask51) {
        OepGenome test51{};
        int found51=0;
        for(int k=0;k<n_units;++k) {
            test51.order[k]=static_cast<std::int8_t>(k);
            const int at51=tile51(ctx.initial_state.friendlies[k].tile_idx);
            for(int j51=1;j51<ctx.action_counts[k];++j51) {
                const auto& ac51=ctx.actions[k][j51];
                const bool city51=at51==7017 && tile51(ac51.landing_idx)==7448 && ac51.target_idx<0;
                const bool shot51=at51==7018 && tile51(ac51.landing_idx)==7019 && tile51(ac51.target_idx)==6804;
                if(((mask51&1) && city51) || ((mask51&2) && shot51)) {
                    found51|=city51?1:2;
                    test51.action_idx[k]=static_cast<std::int8_t>(j51);
                    break;
                }
            }
        }
        if(found51==mask51)study51(test51,"isolated",mask51);
    }
''')
with Path(sys.argv[2]).open("x",encoding="utf8",newline="\n") as out:
    out.write(src)
