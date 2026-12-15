"""Generate two observer translation units for a new scratch directory.
Arguments are the scratch directory (with meter143.hpp), the experimental
copy of src/rules and the original transfer75.cpp. No in-place changes.
"""
from pathlib import Path
import sys
q,game,probe=map(Path,sys.argv[1:])
cpp=(game/'calibrated_combat_model.cpp').read_text('utf8')
p=probe.read_text('utf8')
checks=["same(a.p_siege_capture,b.p_siege_capture)&&same(a.friendly_attrition_mean,b.friendly_attrition_mean)",
        "same(a.p_siege_capture,b.p_siege_capture)&&same(a.friendly_attrition_mean,b.friendly_attrition_mean)&&same(a.p_front_hold,b.p_front_hold)&&same(a.enemy_attrition_mean,b.enemy_attrition_mean)&&same(a.combined_epistemic_sigma(),b.predictive_sigma)",
        "same(a.withdrawal_survival_mean,b.mean)&&same(a.withdrawal_survival_epistemic_std,b.epistemic_std)&&same(a.withdrawal_survival_total_std,b.total_std)"]
# Isolated dual computation. Only the requested version is returned to the caller.
for i,name in enumerate(('urgency','subfront','withdrawal_survival')):
 start=cpp.index('{',cpp.index('CalibratedCombatModel::predict_'+name+'('))+1
 end=cpp.index('\n}',start)
 result=cpp[:start].split('\n')[-1].split()[0]
 part=cpp[start:end]
 cpp=cpp[:start]+'''
    using namespace projection_meter;
    return measured<'''+str(i)+'''>([&]{return predict_all(fv);},[&]()->'''+result+'''{'''+part+'''
    },[](const auto& a,const auto& b){return '''+checks[i]+''';});'''+cpp[end:]
cpp='#include "meter143.hpp"\n'+cpp
p=p.replace('        const auto start=Clock::now();','        projection_meter::begin();\n        const auto start=Clock::now();')
p=p.replace('        const auto stop=Clock::now();','        const auto stop=Clock::now();\n        projection_meter::finish(key.c_str(),stop-start);')
p='#include "meter143.hpp"\n'+p
assert p.count('projection_meter::')==2
for name,s in [('meter-model.cpp',cpp),('meter.cpp',p)]:
 with (q/name).open('x',encoding='utf8',newline='\n')as out:out.write(s)
