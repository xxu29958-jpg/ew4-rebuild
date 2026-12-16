"""Verify every acting controller order, submission and first-round reserve position."""
from pathlib import Path
import json
import sys
from collections import Counter
if not __debug__:raise RuntimeError('enable assertions')
sys.path.insert(0,str(Path(__file__).resolve().parent))
from audit261 import read_records,rows,traces,sha,scan261
from rosters260 import effects,command


def selected(d,ident):
    return [[i.sector,i.mission,i.site,i.money,i.ind,i.food]+
            [u.uid for u in d['U'] if u.id==ident and u.sector==i.sector]
            for i in d['D']if i.id==ident]


def execution(folder,k,seat,rd,record,ingredients,focus,roster):
    result,cmd,cfg=effects(folder,seat,rd)
    issued=[command(v) for v in cmd]
    assert issued[0]==list(map(int,record['command'].split(',')[:6]))
    assert record['input']==record['ready']==result['initial']
    winner=int(record['choice'])
    assert result['first'][3:5]==[winner,int(record['nodes'])]
    match=selected(ingredients,winner)
    noted=[]
    timeline=[]
    submitted={}
    for line in Path(str(folder)+'.log').read_text('utf8').splitlines():
        if not line.startswith(("I ","U ","D ","H ")):continue
        tag,*args=line.split()
        vals=list(map(int,args))
        if tag=='H':
            step,rl,last,new=vals
            assert rl==rd+len(timeline)//2
            assert (new==seat and last!=seat)if not len(timeline)%2 else (new!=seat and last==seat)
            timeline.append({})
        if tag=='I':
            assert vals[0] not in timeline[-1]
            timeline[-1][vals[0]]=vals[1:]
        if tag=='D' and vals[0]==1:noted.append(vals[1:])
        if tag=='U':
            step=vals[0]
            assert step not in submitted
            submitted[step]=vals[1:]
    assert match==noted
    assert len(timeline)==16
    assert len(submitted)==sum(int(v['seat'])==seat for v in cmd)
    for c in cmd:
        if int(c['seat'])!=seat:continue
        rl,uid,kind,src,dst=submitted[int(c['step'])]
        assert [rl,kind,src,dst]==[int(c[f]) for f in ('round','kind','source','target')]
    result["confirmed"]=len(submitted)
    result["directives"]=noted
    result["first_transfer"]=[]
    for uid in sorted(set(y for v in noted for y in v[6:])|roster):
        assert uid in timeline[0]
        result["first_transfer"].append([uid]+[t.get(uid) for t in timeline[:4]]+
                  [[(step,*p) for step,p in submitted.items()if p[0]<rd+2 and p[1]==uid]])
    result["defense"]=[[uid,v[0],v[1],idx] for idx,snap in enumerate(timeline)
                          for uid,v in snap.items() if v[0]==focus]
    result["changes"]=[[int(v[k])for k in ("round","step","previous_seat","new_seat")]
                        for v in rows(folder,"cities")if int(v["tile"])==focus]
    result["local"]=[[int(v[k])for k in ("round","step","seat","actor","victim","actor_loss","victim_loss")]
                     for v in rows(folder,"exchanges") if int(v["target"])==focus and v["applied"]=="1"]
    result["proximity"]=[[step,*p] for step,p in submitted.items() if p[1] in roster and
                          (p[-1]==focus or p[-2]==focus)]
    result["loss"]=dict(sum(result['contacts'].values(),Counter()))
    return result,cmd,cfg


def outcomes(x):
    ans={}
    origin={v[0]:Path(v[2])for v in (l.split(' ',2)for l in (x/'alt-input').read_text('utf8').splitlines())}
    p=x/'other2/direct.tsv'
    trial={v['key']:v for v in traces(p)}
    d1=read_records(p.with_suffix('.parts'))
    for base in sorted((x/'priced').glob('*.tsv')):
        selection=[r for r in traces(base) if r['key']in trial and r['choice']!=trial[r['key']]['choice']]
        if not selection:continue
        d0=read_records(base.with_suffix('.parts'))
        obs=scan261(base.with_suffix('.parts'))
        for l in selection:
            k=l['key']
            assert k not in ans and l['input']==sha(origin[k])
            a,b=d0[k],d1[k]
            assert a['D']==b['D'] and a['U']==b['U']
            assert [(v.id,v.eligible)for v in a['C']]==[(v.id,v.eligible)for v in b['C']]
            assert l['prompts']=='-' and l['version']=='29'
            seat,rd=int(l['seat']),int(l['round'])
            relief=sorted(set((v.sector,v.uid,v.origin,v.focus,v.target,v.eta,v.eta2,v.add,q.credit)
                         for v,q in zip(obs['A'],obs['Q'],strict=True) if v.key==k and v.focus!=v.target))
            focus,={v[3]for v in relief}
            actors={v[1]for v in relief}
            entry={'relief':relief,'seat':seat,'round':rd,'log':[],'plans':[]}
            cmds=[]
            configs=[]
            for mode,(rec,data) in enumerate(((l,a),(trial[k],b))):
                state,c,settings=execution(x/'live'/(k+'-'+str(mode)),k,seat,rd,rec,data,focus,actors)
                cmds.append(c)
                configs.append(settings)
                assert state["first"][-1]==mode
                entry['log'].append(state)
                entry['plans'].append(data['C'])
            assert configs[0]==configs[1]
            u,v=entry['log']
            assert u['first'][5]==v['first'][5]
            assert u['states'][seat]['cuts'][0]==v['states'][seat]['cuts'][0]
            for i,(e,g)in enumerate(zip(*cmds)):
                if any(e[z]!=g[z]for z in ("round","delegated"))or command(e)!=command(g):
                    entry['first_change']=[i+1,command(e),command(g)]
                    break
            else:
                assert u['final']==v['final'] and len(cmds[0])==len(cmds[1])
            ans[k]=entry
    return ans


if __name__=="__main__":
    print(json.dumps(outcomes(Path(sys.argv[1])),indent=1,sort_keys=True))
