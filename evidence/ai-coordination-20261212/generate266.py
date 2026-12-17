"""Observe consumed predictions and the resulting national menu without new input to play."""
from pathlib import Path
import sys
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent


def observe(root,out,select):
    out.mkdir()
    for file,fv,idx,tag,fields in (
        ('theater_joint_intel','fv_urg','pred_urg','U',['p_siege_capture','friendly_attrition_mean']),
        ('theater_forward_state','fv','pred','F',['p_siege_capture','p_front_hold','friendly_attrition_mean',
                   'enemy_attrition_mean','predictive_sigma' if select else 'combined_epistemic_sigma()']),
        ('theater_forward_model','fv_wdr','pred_wdr','W',(['mean','epistemic_std'] if select else
                   ['withdrawal_survival_mean','withdrawal_survival_epistemic_std']))):
        text=(root/'src/rules'/(file+'.cpp')).read_text('utf8')
        anchor,=[line for line in text.splitlines() if 'const auto '+idx+' = default_calibrated_combat_model().'in line]
        assert ('.predict_all(' in anchor)!=select
        call="audit266::prediction('%s',%s,{%s});"%(tag,fv,','.join(idx+'.'+k for k in fields))
        new=text.replace(anchor,anchor+'\n'+call)
        (out/(file+'.cpp')).write_text('#include "observe266.hpp"\n'+new,'utf8',newline='\n')
    text=(root/'src/rules/theater_ismcts.cpp').read_text('utf8')
    anchor='    ew4::search::run(model, limits, canonical_count, trace);'
    assert text.count(anchor)==1
    new=text.replace(anchor,anchor+'\n    audit266::decisions(trace,country,round,config.max_node_budget);')
    (out/'trace.cpp').write_text('#include "observe266.hpp"\n'+new,'utf8',newline='\n')


if __name__=='__main__':
    observe(Path(sys.argv[1]),Path('whole'),False)
    observe(Path(sys.argv[2]),Path('asked'),True)
