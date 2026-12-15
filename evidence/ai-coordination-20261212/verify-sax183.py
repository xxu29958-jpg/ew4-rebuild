"""Offline verification of a fixed local menu and two explicitly conditional replies."""
import hashlib
import json
import sys
from fractions import Fraction as Q
from pathlib import Path

if not __debug__:
    raise SystemExit("assertions needed")
folder=Path(__file__).resolve().parent
sys.path.insert(0,str(folder.parents[1]/"tools"))
from strategy_lab.continuation import WorldSet
from strategy_lab.recourse import Study,Observation,Payoff,solve_independent

raw=(folder/"sax183.json").read_bytes()
assert hashlib.sha256(raw).hexdigest()=="9d7ede0b182d28a020e7d1b8ce9ff31a650ec21a8caa14e81fa97e72bd0c276a"
data=json.loads(raw)
def one(rows):
    value,=rows
    return value

def local(first,response,later):
    # The engine rounds the two increments individually.
    def nearest(n):
        return (1 if n>=0 else -1)*((abs(n)+50)//100)
    return first+nearest(85*response)+nearest(45*later)

def destinations(step,sequence):
    units={r[0]:r[2]for r in step['U']}
    menu={tuple(r[:2]):r for r in step['A']}
    return [(units[u],*menu[u,a][2:5])for u,a,_ in sequence]

heads=[]
for phase in data['phases']:
    assert phase["root"][1:7]==['23','1','5509','1','1.8','5509']
    high,seq=one(phase['B'])
    assert high[-1]==high[-3] and int(high[-1])==max(int(x[0][-1])for x in phase['F'])
    for r,order in phase['F']:
        assert local(int(r[1]),int(r[3]),int(r[5]))==int(r[6])
    heads.append(next((actor,dest)for actor,act,dest,_ in destinations(phase,seq)if act!='0'))
assert heads==[('136','5073'),('134','5294'),('135','5509')]
phase=data['phases'][0]
assert [(u,t)for u,_,t,_ in destinations(phase,one(phase['B'])[1])]==heads
assert sorted(w for u,w,_ in phase['L']if u=='0')==sorted(r[2]for r in data['local']if r[2]!='5075')
assert len(phase['S'])==33 and len(phase['F'])==7
rare=one([x for x in phase['S'] if ('136','2','5508','-1')in destinations(phase,x[1])])
assert rare[0][1]=='42' and [(w,v)for _,_,w,v in destinations(phase,rare[1])]==[
    ('5508','-1'),('5075','4860'),('5077','4644')]
assert not any(('136','2','5508','-1')in destinations(phase,x[1])for x in phase['F'])
assert one({tuple(x[1:6]) for x in phase['parts']if x[0]==phase['G'][0][0][0]})==('108','0','211.5','-27','30.5775')
scores={}
for r in data['local']:
    assert r[5]=='0' and r[7]==r[9]=='1' and r[11]==r[12]
    assert r[13:]==[r[2],'5294','5509']
    assert local(int(r[6]),int(r[8]),int(r[10]))==int(r[11])
    scores[r[2]]=int(r[11])
assert len(scores)==9 and sorted(scores,key=scores.get,reverse=True)[:3]==['5508','5507','5073']

worlds=('attack','idle')
outcomes={}
for w in worlds:
    turn=data[w]
    for r in turn:
        if r[0]=='Q':
            assert local(*map(int,r[2:5]))==int(r[5])
            if w=='attack':assert int(r[5])==scores[r[1]]
            outcomes[w,r[1]]=int(r[5])
    assert sum(r[0]=='pass' for r in turn)==(0 if w=='attack'else 4)
    assert sum(r[:6]==['s2','1','4860','3','5293','5509'] for r in turn)==(4 if w=='attack'else 0)

actions=('5073','5508','5507','5075')
assert len(outcomes)==8
scope=WorldSet(data['tactic'],'23/5075','two conditional replies/three local plies',worlds)
def audit(p,risk):
    mass=p.numerator,p.denominator-p.numerator
    obs=tuple(Observation(w,'unknown',n)for w,n in zip(worlds,mass,strict=True))
    pay=tuple(Payoff(w,k,x)for (w,k),x in outcomes.items())
    # A single menu for both responses. No choice based on the future reply.
    problem=Study(scope,obs,(('unknown',actions),),pay)
    result=solve_independent(problem,weight=risk,alpha=Q(1,4))
    def exact(k):
        a,b=(outcomes[w,k]for w in worlds)
        mean=p*a+(1-p)*b
        cheap=p if a<b else 1-p
        m=min(1,4*cheap)
        return (1-risk)*mean+risk*(m*min(a,b)+(1-m)*max(a,b))
    best=max(map(exact,actions))
    assert result.score==best
    assert set(result.policies())=={(k,) for k in actions if exact(k)==best}
    return exact('5508')-exact('5073')

probs={Q(i,1000)for i in range(1,1000)}|{Q(105,149),Q(675,851)}
for risk,cut in [(0,Q(105,149)),(Q(1,4),Q(675,851))]:
    for p in probs:
        margin=audit(p,risk)
        assert (margin>0)==(p>cut) and (margin==0)==(p==cut)
assert audit(Q(3,4),0)==Q(27,4) and audit(Q(3,4),Q(1,4))==Q(-147,16)

original=data['windows']['5073']
for k,w in data['windows'].items():
    h=data['home'][k]
    assert one([r for r in h if r[0]=='N'])[5:7]==['80','9']
    assert {(r[3],r[-1])for r in h if r[:2]==['R','1']}=={(u,'5509')for u,_ in heads}
    plan=one([r for r in h if r[:2]==['P','3']])
    assert plan[5:10]==['5075','0','1','5509','136'] and plan[19:21]==['5075',k]
    assert all(r[6]=='1' for r in h if r[0]=='A') and h[-1][7]=='0'
    assert h[-1][-1]==data['tactic'] and h[-1][-3]==data['home']['5073'][-1][-3]
    assert w[-1][2:10]==['player','2','0','8','46','8','766',k]
    assert w[-2][-1]==original[-2][-1]
    assert [r for r in w if r[0]=='A']==[r for r in original if r[0]=='A']
    assert [r[:-1]for r in w if r[0]=='N']==[r[:-1]for r in original if r[0]=='N']
    fees=[int(r[-1])for r in w if r[0]=='N']
    assert sum(fees)==766 and max(fees)<=96
    assert [r[3]for r in w if r[0]=='B']==list(map(str,range(24,32)))
    z={r[2]:r[3:]for r in w if r[0]=='Z'}
    assert z['5509']==['23','23','135','90']and z['5294']==['23','23','134','120']
    assert z[k]==['23','23','136','98'] and z['5073'][0]==('23'if k=='5073'else '6')
assert any(r[4:6]==['4860','4861'] and r[1]=='1'for r in data['old']['commands'])
assert any(r[4:6]==['5506','5073'] and r[1]=='2'for r in data['old']['commands'])
print("3 actors, 9 conditional landings including wait, 4 paired replies,",
      len(probs)*2,"risk comparisons, 3 handoffs to player")
