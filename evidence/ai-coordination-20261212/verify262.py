"""Second join in chronological order. Distinguish a failed simulation from
a later change of plan. Check member, exact move/strike, order and settlement.
"""
from collections import defaultdict,Counter
from pathlib import Path
from hashlib import sha256
import json
import sys
if not __debug__:raise RuntimeError('enable assertions')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
import audit262


def forward(x,label):
    place="collision" if (x/"collision"/(label+".proof")).exists() else "paid"
    root=x/place
    events={}
    alive=defaultdict(list)
    staged=[]
    checks={}
    count=Counter()
    for row in (root/(label+".audit")).read_text().splitlines():
        t=row.split()
        if t[0]=='Y':
            step,actor,phase=map(int,[t[1],t[3],t[4]])
            assert (step,actor) not in events
            events[step,actor]=phase
        if t[0]=='X':
            dst,origin,actor,gate,menu,identity=map(int,t[1:])
            assert (origin,actor) not in checks
            checks[origin,actor]=(dst,gate,menu)
        if t[0]=='N':count['sequences']+=1
    # Each prediction lives to the first opportunity of this member,
    # whether or not the goal, menu or position still agrees.
    cases=[]
    chains=[]
    orders=[]
    def settle(actor,issued=None):
        pending=alive.pop(actor,[])
        for i,(p,action,condition) in enumerate(pending):
            if action is None:continue
            phase=events[p,actor]
            outcome='partial'if phase==4 else'done'if phase>=5 else'declined'
            if issued is None:
                report='missing'
                seen=0
            else:
                seen,current=issued
                j,why,listed=checks.pop((p,actor))
                assert seen==j
                if action==current:report='same'
                elif why==6:report='occupied'
                elif why==10:report='target'
                elif why in (1,5,9):report='unobservable'
                elif why in (0,13):report={1:'in_menu',0:'off_menu',-1:'outside'}[listed]
                else:report='changed'
            cases.append((p,actor,outcome,report,condition,int(i==len(pending)-1),seen))
    def finish():
        assert not staged
        for uid in list(alive):settle(uid)
        for first,plan in chains:
            tail=[order for step,order in orders if step>first]
            points=[next((i for i,v in enumerate(tail)if v[0]==a[0]),None)for a in plan]
            count['multi']+=1
            if all(j is not None and tail[j]==a for j,a in zip(points,plan)):
                count['same']+=1
                if points==sorted(points):
                    count['monotone']+=1
                    if points==list(range(len(points))):count['consecutive']+=1
        chains.clear()
        orders.clear()
    for row in (root/(label+".tsv")).read_text().splitlines():
        t=row.split()
        if t[0]=='R':finish()
        if t[0]=='G':
            unit,k,landing,target,condition=map(int,t[6:11])
            src=int(t[5])
            actual=(unit,src,landing,target) if k in (1,3) else (unit,src,landing) if k==2 else None
            staged.append((unit,actual,'conditional' if condition else 'ordinary'))
        if t[0]!='P':continue
        if t[13]!='1':continue
        step=int(t[1])
        src,unit,k,via,target=map(int,t[14:19])
        if k not in (65568,65584,65600,65616):
            assert not staged
            continue
        if k==65568:actual=(unit,src,via) if via!=src else None
        elif k==65584:actual=(unit,src,src,via)
        elif k==65600:actual=(unit,src,via,target)
        else:actual=(unit,src,via,target,'card')
        settle(unit,(step,actual))
        if actual is not None:orders.append((step,actual))
        if staged:
            found=[]
            tail=[]
            for uid,original,condition in staged:
                if uid==unit:
                    found.append(original)
                    continue
                alive[uid].append((step,original,condition))
                if events[step,uid] in (5,6):tail.append(original)
            assert found==[actual]
            if tail:chains.append((step,tail))
            staged.clear()
    finish()
    assert not checks
    return sorted(cases),count


def validate(x,expected):
    for label,item in expected["traces"].items():
        direct,c=forward(x,label)
        summary,reverse=audit262.account(x,label)
        assert json.loads(json.dumps(summary))==item
        assert reverse==direct
        assert c.pop('sequences')==item['readout']['paid']['witnesses']
        assert c==item['readout']['suffix']
    # An earlier observer distinguished a failed follow-up attempt and a no-op.
    tag='alt35-1'
    pre=x/'paid'/(tag+'.tsv')
    retry=x/'collision'/(tag+'.tsv')
    assert json.loads(Path(str(pre)+'.bill').read_text())==expected['failed']
    assert audit262.sha(pre)==expected['failed']['sha']
    assert 'aliased transitions'in Path(str(pre)+'.stderr').read_text()
    assert retry.with_suffix('.audit').read_bytes().startswith(pre.with_suffix('.audit').read_bytes())
    assert retry.read_bytes().startswith(pre.read_bytes().rsplit(b'O 14900 ',1)[0])


def total(m,key,group='readout'):
    result=Counter()
    for t in m['traces'].values():result.update(t[group].get(key,{}))
    return result


def validate_totals(m):
    assert set(m['traces'])=={'alt35-0','alt35-1','nr36_2-0','nr36_2-1'}
    for name,t in m['traces'].items():
        a=t['readout']
        b=t['orders']
        fee=b['search']
        assert fee['max_eval']<=52 and fee['max_replay']<=9 and max(fee["max_third"],fee["max_second"])<=10
        assert fee['eval']+fee['replay']==a['paid']['calls']
        assert a['paid']['witnesses']==a['opening']['orders']+a['opening']['wait']
        assert a['paid']['rejects']+a['phases']['done']==b['genomes']['moves']
        assert a['phases']['done']==sum(a['every_done'].values())+a['opening']['orders']
        assert a['suffix']['consecutive']<=a['suffix']['monotone']<=a['suffix']['same']<=a['suffix']['multi']
        assert t['cost']['code']==0 and t['cost']['sha']==t['fingerprint']['log']
    assert sum(t['steps']for t in m['traces'].values())==62731 and m['failed']['code']==1
    assert sum((t['orders']['screens']for t in m['traces'].values()),[])==[[3910,38,0,7,-116,12,-128]]
    assert sum((t['collision']for t in m['traces'].values()),[])==[[14900,1,6,6,-1,0,2,2,1,1]]
    national=total(m,'national','orders')
    assert national['reviews']==984 and national['nodes']==92553
    assert national['chosen_nodes']+national['other_nodes']+national['screen_nodes']==92553
    assert total(m,'execution','orders')==dict(first=16205,following=844,advisor=1546)
    assert total(m,'billed')==dict(moves=3636,nodes=51967,strikes=309)
    a=total(m,'paid')
    assert (a['calls'],a['degraded'],a['witnesses'],a['rejects'])==(289398,195532,9817,1573)
    assert not (a['zero'] or a['panic'])
    assert total(m,'suffix')==dict(multi=3973,same=922,monotone=768,consecutive=514)
    assert total(m,'every_done')==dict(same=4523,in_menu=3998,occupied=1627,off_menu=425,outside=206,target=83,missing=34)
    assert total(m,'recent_done')==dict(same=1617,in_menu=1057,occupied=175,off_menu=92,outside=80,target=1,missing=12)
    assert sum(total(m,'every_declined').values())==1525
    assert sum(total(m,'every_partial').values())==48
    assert sum(total(m,'every_done').values())==10896
    assert total(m,'every_declined')['same']==121
    prior=json.loads((here/'sites261.json').read_text('utf8'))
    for t,item in m['traces'].items():
        case,arm=t.rsplit('-',1)
        ref=prior['play'][case]['log'][int(arm)]
        assert item['steps']==ref['steps']
        assert item['orders']['national']['nodes']==ref['nodes']
        assert item['fingerprint']['origin']==ref['initial']and item['fingerprint']['target']==ref['final']


if __name__=='__main__':
    raw=(here/'sequences262.json').read_bytes()
    assert sha256(raw.replace(b'\r\n',b'\n')).hexdigest()=='88c256fecf9408d422ca41bbd0a0f149d859de5b19c7fa012295fa26572c46b6'
    m=json.loads(raw)
    validate_totals(m)
    if len(sys.argv)>1:validate(Path(sys.argv[1]),m)
    print('262 OK. Ordered primary actions, conditional failures and subsequent opportunity')
