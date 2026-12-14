"""Emit the unpublished parts of the winner comparison for eight small decisions.

Run on the output of choice47-instrument.py. No save or game is needed.
"""
from pathlib import Path
import sys

src = Path(sys.argv[1]).read_text(encoding='utf8')
boards = Path(__file__).with_name('choice47-boards.cpp').read_text(encoding='utf8')
marker = 'thread_local Analysis* stats=nullptr;'
assert src.count(marker) == 1
src = src.replace(marker, marker + r'''
void detail(const ClusterContext& ctx, const OepGenome& g, const char* stage, int index) {
    const auto world=[&](int t) {return t<0 ? -1:ctx.initial_state.tiles[t].world_tile;};
    std::cout << probe_mode << '\t' << stage << '\t' << index << '\t' << g.signature
              << '\t' << g.ply1_score << '\t' << g.ply2_delta << '\t' << g.ply3_gain
              << '\t' << g.total_score << '\t' << g.rank_key << '\t';
    bool first=true;
    for (int i=0;i<ctx.initial_state.friendly_count;++i) {
        const int u=g.order[i];
        const auto& a=ctx.actions[u][g.action_idx[u]];
        if(a.kind==OepActionKind::wait)continue;
        if(!first)std::cout << ',';
        first=false;
        const int start=ctx.initial_state.friendlies[u].tile_idx;
        std::cout << world(start) << '/' << world(a.landing_idx) << '/' << world(a.target_idx)
                  << '/' << int(g.blitz_idx[u]) << '/';
        const auto& b=ctx.blitz_options[u][g.blitz_idx[u]];
        if (!g.blitz_idx[u]) std::cout << '-';
        else if (!blitz_can_change_rollout(a,b,start)) std::cout << 'x';
        else std::cout << (b.kind==OepActionKind::attack_only?'a':'m') << world(b.dest_idx);
    }
    if (first) std::cout << '-';
    std::cout << '\n';
}
''')
for anchor, addition in [
    ('        if (deferred)\n            original_calls',
     '        for (int j=0;j<fin_count;++j) detail(ctx,finalists[j],j<ordinary_finalists?"ordinary":"guard",j);\n'),
    ('        // Only the winner is consumed.',
     '        for(int j=0;j<fin_count;++j) detail(ctx,finalists[j],"final",j);\n'
     '        detail(ctx,earlier,"earlier",0);\n'),
    ('    stats->best=best.signature;', '    detail(ctx,best,"selected",0);\n')
]:
    assert src.count(anchor) == 1
    src = src.replace(anchor, addition + anchor)
with Path(sys.argv[2]).open('x', encoding='utf8', newline='\n') as f:
    f.write(src)
head = boards[:boards.index('int standard()')]
for group, cases in [('standard', [5, 29, 110, 117]), ('boundaries', [652, 653, 658, 659])]:
    start = boards.index('int ' + group + '() try {')
    unit = boards[start:boards.index('\n}', boards.index('} catch', start)) + 2]
    unit = unit.replace('    const auto d = make_defs();', '    const auto d = make_defs();\n    int seq = 0;')
    key = '        auto tb = make_board(9, 5, true);'
    guard = ' && '.join('seq != ' + str(i) for i in cases)
    unit = unit.replace(key, '        ++seq;\n        if (' + guard + ') continue;\n'
                       f'        std::cout << "INPUT\\t{group}\\t" << seq << \'\\n\';\n' + key)
    head += unit + '\n'
head += 'int main() { return standard() || boundaries(); }\n'
with Path(sys.argv[3]).open('x', encoding='utf8', newline='\n') as f:
    f.write(head)
