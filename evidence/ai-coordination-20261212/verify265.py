"""Run with no args for the public checks. Optional path rebuilds from raw counters."""
import copy,hashlib,json,re,sys
from collections import Counter
from pathlib import Path
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from profile265 import check_panels,measured
from read265 import collect
from cross265 import validate


def verify(d):
    lib=d['library']
    assert Counter(k.partition('/')[0]for k in lib)=={'algorithms':21,'search':18,'strategy_lab':38}
    for k,v in lib.items():
        assert bool(v['units'])==('hits'in v)
        assert all('..'not in p and not Path(p).is_absolute()for p in v['direct']+v['units'])
        assert v['direct'] and v['limit'] and v['source'] and v['role'] and v['output']
        assert re.fullmatch('[a-f0-9]{64}',v['hash'])
        if 'hits'in v:
            assert v['line']>0 and v['hits']>=0 and v['method']
            assert not any(z==k and n==v['line']for z,n,t in d['check']['missing'])
            assert not k.startswith('strategy_lab/')
    assert sum(v.get('hits',0)>0 for v in lib.values())==27
    assert [k for k,v in lib.items()if v.get('hits')==0]==['algorithms/replenishment.hpp']
    assert not lib['algorithms/matching.hpp']['units']
    assert d['check']['checked']==3204 and len(d['check']['missing'])==18
    assert d['check']['extra']==[['persistence/game_save.cpp',443,2185826040]]
    assert d['compiled']==76 and d['objects']==85
    bills=d['paired']
    assert len({bills[name]['sha'] for name in ('tracked','drop0.out','drop1.out')})==1
    assert bills['drop0.out']['errors']==bills['drop1.out']['errors']
    assert len(set(d['builds'].values()))==3
    assert all(v['code']==0 and v['peak']>0 and v['ns']>0 for v in bills.values())
    counts={k:v[0]for k,v in d['chain'].items()}
    c=d['conditional']
    assert c==check_panels(d['panels'])
    assert c['paid']==3533
    assert c['roots']==counts['theater_joint_tree:943']==lib['search/continuation.hpp']['hits']==38
    assert c['shared']==lib['search/panel_search.hpp']['hits']==31
    assert c['priced_roots']==c['full_priced']==4
    assert c['support']==[31,29,21,21,21,21] and c['strict_price']==[0,0,2,1,1,0]
    assert counts['ai_oep_rollout:74']==16443+3463
    assert counts['ai_oep_rollout:431']==3432 and counts['ai_oep_rollout:646']==3749
    assert counts['ai_execution:580']==d['records']['$']==830
    assert counts['country_turn:310']==d['records']['@']==d['records']['=']==45
    assert d['records']['!']+d['records']['~']==2754
    a,w,r=[d['usage'][k]for k in ('theater_forward_state:49','theater_forward_model:773','theater_joint_intel:965')]
    assert a==counts['theater_forward_state:44']
    assert a+w+r==counts['calibrated_combat_model:26']==lib['algorithms/bayesian.hpp']['hits']
    assert 5*(a+w+r)-(4*a+w+2*r)==9367


def mutations(data):
    def bad(*path):
        d=copy.deepcopy(data)
        item=d
        for k in path[:-2]:item=item[k]
        item[path[-2]]=path[-1]
        try:verify(d)
        except AssertionError:return 1
        raise RuntimeError(('accepted',path))
    n=bad('library','algorithms/matching.hpp','units',['src/rules/ai_front.cpp'])
    n+=bad('library','search/panel_search.hpp','hits',0)
    n+=bad('panels',0,0,2,95)+bad('panels',0,1,0,0,876)+bad('panels',0,2,0,-1,5)
    n+=bad('usage','theater_forward_model:773',76)+bad('paired','drop0.out','sha','0'*64)
    n+=bad('records','$',831)+bad('chain','ai_oep_rollout:74',0,16443)
    return n


if __name__=='__main__':
    f=here/'inventory265.json'
    data=json.loads(f.read_text('utf8'))
    verify(data)
    assert hashlib.sha256(f.read_text('utf8').encode()).hexdigest()=='224d71cb5aa999f607f36d02e63fb67df9295bc2c8a290096d38f928f16e5982'
    print('77 modules, 38 roots, 45 controllers, rejected',mutations(data))
    if len(sys.argv)>1:
        folder=Path(sys.argv[1]).resolve()
        assert data==measured(folder)
        print('reconstructed with private record')
        if len(sys.argv)>2:
            counters=collect(folder,sys.argv[2])
            assert json.loads(json.dumps(counters))==json.loads((folder/'gcov.json').read_text('utf8'))
            assert data['check']==validate(folder,sys.argv[2],counters)
            print('reconstructed with GCC counters')
