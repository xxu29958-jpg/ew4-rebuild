"""Independent reverse joins of last predictions and actual root alternatives."""
import sys,json
from collections import Counter,defaultdict
from pathlib import Path
from hashlib import sha256
if not __debug__:raise RuntimeError("enable assertions")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
import audit263 as study
from audit256 import plan_key


def reverse(x,k,v):
    loc=x/'take'
    windows=defaultdict(list)
    used=defaultdict(list)
    billed={}
    prices={}
    unique={}
    cycles={}
    for raw in reversed((loc/(k+'.receipts')/'paid').read_text('utf8').splitlines()):
        tag,*nums=raw.split()
        row=list(map(int,nums))
        step=row[0]
        if tag=='I':
            windows[row[1]].append(row)
        if tag=='P':
            cycles[step]=row[1:3]
            billed[step]=row[6]
        if tag=='V':
            prices[step,row[1]]=row[3]
        if tag=='A':used[step].append(row)
        if tag=='L':
            assert step not in unique
            unique[step]=row
    assert sorted(unique)==[z[0]for z in v['entries']]
    consumes=defaultdict(list)
    for raw in (loc/(k+'.log')).read_text('utf8').splitlines():
        if not raw.startswith("P "):continue
        p=study.log.parse(raw.split())
        if p.valid and p.kind in (65568,65584,65600,65616):
            consumes[p.unit].append((p.tick,plan_key(p)[1:],p.winner))
    equivalent=set()
    for unit,history in windows.items():
        for cur in history:
            if not cur[10]:continue
            t=cur[0]
            act,=[g for tick,g,winner in consumes[unit]if tick==t and winner=="oep_tactics"]
            assert tuple(cur[2:6])==act
            prev=next((r for r in history if r[0]<t),None)
            if not prev or prev[3]==0 or prev[6]<5 or cycles[prev[0]]!=cycles[t]:continue
            if any(prev[0]<=i<t for i,_,_ in consumes[unit]):continue
            equivalent.add(t)
            u=unique[t]
            assert u[1:3]==prev[:2] and u[7:11]==prev[2:6] and u[11:15]==cur[2:6]
            chosen=[(idx,prices[t,idx]) for _,idx,phase,head in used[t]
                    if head==u[3]and phase in (5,6) and (t,idx)in prices]
            assert u[24]==len(chosen) and u[25]==max((val for idx,val in chosen),default=study.none)
    assert equivalent==set(unique) and sum(billed.values())==v['count']['billed']


def validate(r):
    cohort=r['cohort']
    assert len(cohort)==len({v['input']for v in cohort.values()})==24
    total=Counter()
    bins=defaultdict(Counter)
    for key,v in cohort.items():
        assert v['tier']==int(key[0]) and v['test']==(int(key[-1])>1)
        n,b=v["count"],v["bill"]
        assert n['ranked']==b['search'] and n['better']==n['over']==0
        assert n["billed"]==b['eval']+b['replay']
        assert n['extended']==sum(n.get("horizon"+str(i),0) for i in range(4))
        assert n.get("seen",0)==len(v['entries'])
        total.update(n)
        for row in v['entries']:
            (i,top,old,unit,src,kind,via,target,now,fresh,dest,goal,same,aligned,listed,first,ok,extended,
             done,head,lead,priced,score,inner,tested,legal,tag,label)=row
            assert old<i and same==(row[4:8]==row[8:12]) and aligned and src==now
            assert first>=ok>=done>=priced and first>=head>=lead>=priced
            assert first>=extended>=done and extended>=lead and legal<=tested<=listed
            assert top>=inner>=score and (priced>0)==(score!=study.none)
            if same:
                assert label=='retained' and priced and score==top
            elif not legal:
                assert label==('guarded' if listed else 'omitted')
            elif priced:
                assert label==('other'if fresh==0 else 'equal'if top==score else 'lower')
            elif done:assert label=='inside'
            elif ok:assert label=='first_only'
            elif first:assert label=='not_realised'
            else:assert label=='not_sampled'
            assert tag=={'equal':1,'lower':2}.get(label,0)
            bins[v["test"]][label]+=1
    assert (total['seen'],total['ranked'],total['billed'],total['extended'])==(898,3137,85509,17318)
    for k,v in bins.items():
        assert sum(v.values())==(582 if k else 316)
        for name,q in v.items():
            assert q==sum(c['count'].get(name,0)for c in cohort.values()if c['test']==k)
    eligible=defaultdict(list)
    for key,v in cohort.items():
        for tag,(i,o) in v['selected'].items():
            wanted='equal'if tag=='tie'else'lower'
            row=next(z for z in v['entries']if z[-1]==wanted)
            assert [i,o[9],o[11],o[0],*o[5:9],*o[1:5]]==row[:12] and o[10]==row[22]
            eligible[v['test'],v['tier'],tag].append((v['input'],key,o))
    totals=Counter()
    for t in r["pairs"]:
        key=t['key']
        _,k,o=min(eligible.pop((t['test'],int(key[0]),t['tag'])))
        assert key==k and o==t['offer'] and t['gap']==o[9]-o[10]>=0
        a,b=t["arms"]
        assert a['initial']==a['input']==b['input']==b['initial'] and a["setup"]==b["setup"]
        assert a['end']['round']==b['end']['round']==t['round']+4
        for item in (a,b):
            counts=item['bill']
            assert counts['nodes']<=96*counts['reviews']
            assert counts['max_eval']<=52 and counts['max_replay']<=9
            assert counts['max_second']<=10 and counts['max_third']<=10
            totals.update(counts)
        assert t['changed']==next((i for i,(u,v)in enumerate(zip(a['first'],b['first']),1)if u!=v),0)
        assert (a['final']==b['final'])==(not t['changed'])
        people=tuple(sorted(v[0]for v in a['position']))
        assert people==tuple(sorted(set(t['seats']+[t['seat']])))
        assert t['seats']==[u[0]for u,v in zip(a['position'],b['position'],strict=True)if u!=v]
    assert totals['steps']==128486 and not eligible and len(r['pairs'])==14
    print(dict(total=total["ranked"],audit=total["seen"],billed=total["billed"],
               groups=dict(bins),arms=28,steps=totals['steps']))


if __name__=='__main__':
    record=here/'outcomes263.json'
    assert sha256(record.read_bytes()).hexdigest()=='1b85a4b42101fce4ace49c0d6811f1c3d56a8104037e5f882f660bff842a1acf'
    r=json.loads(record.read_bytes())
    validate(r)
    if len(sys.argv)>1:
        root=Path(sys.argv[1])
        assert r==study.study(root)
        for k,v in r['cohort'].items():reverse(root,k,v)
        print('checked local archives and reverse joins')
