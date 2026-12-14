"""Emit a short authoritative consumer or an isolated proposal observer. Run at the checkout root."""
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
base = 'bea5a25eca2987f052f1d4b2c709bb0d0a1b6f67'
fixed = 'c8312c2e01f2aea15dad55f9d373179ccedc6740'
mode, name = sys.argv[1:]


def source(revision, file):
    return subprocess.check_output(['git', 'show', revision + ':' + file]).decode('utf8').replace('\r\n', '\n')


def replace(src, a, b):
    if src.count(a) != 1:
        raise ValueError(a)
    return src.replace(a, b)


if mode == 'slice':
    code = source(base, 'evidence/ai-coordination-20261212/directive44.cpp')
    code = replace(code, '    for (;;) {', r'''    for (;;) {
        // A checkpoint can start with an earlier order pending review.
        // Stop after the new decision, its first settlement and any payable
        // follow-up. With an output path keep the whole remaining handover.
        if (output.empty() && tick) {
            if (!g.ai.submitted && !g.ai.followup) break;
            if (!g.ai.submitted && g.ai.followup && g.ai.followup->kind==AiCommandKind::card &&
                !can_play_card(b,defs,g.turn.current_country,g.ai.followup->card,g.ai.followup->target)) break;
            require(tick < 4,"Unexpected continuation");
        }''')
    code = replace(code, '        const auto ended=b.countries.at(seat).resources;', r'''        if (tick_result.plan && tick_result.plan->kind==AiPlanKind::move_or_wait && w.target>=0 &&
            src!=dst && src>=0 && dst>=0 && CandidateDecision::built) {
            require(!march_leaves_directive(b,seat,src,dst,w.target,
                 defs.ai_ablation.operator_trial.coord_handoff(seat)), "Invalid ordinary departure");
        }
        const auto ended=b.countries.at(seat).resources;''')
    code = replace(code, 'if (tick_result.plan && tick_result.plan->kind', 'if (tick==1 && tick_result.plan && tick_result.plan->kind')
elif mode in ('before','after'):
    rev = base if mode == 'before' else fixed
    code = source(rev, 'src/rules/ai_strategy.cpp')
    code = '#include <iostream>\n' + code
    code = replace(code, '        bool transport = embark(landing);',
                   '        const int first_landing = landing;\n        bool transport = embark(landing);')
    guard = 'ordered && compatible < 0 && (!transport || sector_order)'
    code = replace(code, '        if (' + guard + ') continue;', r'''        const bool blocked = ''' + guard + r''';
        std::cerr << "M\t" << active_country << '\t' << source << '\t' << context.directive_target
                  << '\t' << country_id << '\t' << best_target << '\t' << first_landing
                  << '\t' << compatible << '\t' << try_transport << '\t' << transport
                  << '\t' << candidate.first << '\t' << candidate.second << '\t' << candidate.score
                  << '\t' << blocked << '\n';
        if (blocked) continue;''')
    code = replace(code, '    return select_ai_candidate(position,request->source,candidates);',
                   r'''    for(const auto& c:candidates)
        std::cerr<<"F\t"<<country<<'\t'<<request->source<<'\t'<<c.first<<'\t'<<c.second<<'\t'<<c.score<<'\n';
    return select_ai_candidate(position,request->source,candidates);''')
else:
    raise ValueError(mode)
with Path(name).open('x', encoding='utf8', newline='\n') as out:
    out.write(code)
