"""Trace assigned membership to screening, actual first order, later actions and both endpoints."""
from pathlib import Path
from collections import Counter,defaultdict
import json
import sys
if not __debug__:raise RuntimeError("assertions required")
sys.path.insert(0,str(Path(__file__).resolve().parent))
from ledger260 import reconstruct,source,traces,digest,sha
from audit259 import rows,bill

def group(k):
 if k.startswith('h'):return 'orig'
 if k.startswith('v'):return 'version'
 if k.startswith('s')and k[1:].isdigit():return 'cold'
 if k.startswith('ng'):return 'global'
 if k.startswith('nr'):return 'dispatch'
 if 'cycle'in k:return 'opening'
 return 'late'
def changes(old,trial):
 return {k:(old[k],v) for k,v in trial.items() if old[k]['settled']!=v['settled']}
def choose(dev,n=4):
 ordered=sorted((v[0]['input'],k) for k,v in dev.items()if v[0]['prompts']=='-' and v[0]['version']=='29')
 selected={}
 for _,k in ordered:selected.setdefault(group(k),k)
 keys=list(selected.values())
 return (keys+[k for _,k in ordered if k not in keys])[:n]
def prior(x):
 return {p['key']:p for f in sorted((x/'eligible').glob('*.tsv')) for p in traces(f)}
def after(x,name='joint'):
 return {p['key']:p for p in traces(x/'shadow'/(name+'.tsv'))}

def samples260(x):
 groups={'joint':set(),'ratio':set(),'condition':set(),'supply':set()}
 for file in sorted((x/'base').glob('*.parts')):
  for d,m,p,o,once in source(file.open(encoding='utf8')):
   if not once:continue
   c,est=reconstruct(d,m,p,o)
   if c['moved_lines']:groups['joint'].add(d['k'])
   if c['health']:groups['ratio'].add(d['k'])
   if c['flag'] or c['supply']:groups['condition'].add(d['k'])
   if c['supply']:groups['supply'].add(d['k'])
 return groups


def command(row):
    return [int(row[k]) if k!="kind" or row[k].isdecimal() else row[k] for k in ("kind","seat","source","target","card","offer")]


def effects(folder,seat,first_round):
    log=Path(str(folder)+'.log')
    records=log.read_text('utf8').splitlines()
    stats=json.loads(records[-1])
    steps=int((folder/'steps.txt').read_text("utf8"))
    assert steps==stats['steps'] and stats['player_won'] is None and stats['round']==first_round+8
    reviews=[list(map(int,l.split()[1:])) for l in records if l.startswith("R ")]
    assert reviews[0][0]==1 and reviews[0][1:3]==[first_round,seat]
    assert all(0<=v[4]<=96 for v in reviews)
    evidence={'bill':bill(log),'steps':steps,'reviews':len(reviews),'nodes':sum(y[4] for y in reviews),
              'round':stats['round'],'first':reviews[0],'initial':sha(folder/'initial.ew4save'),
              'final':sha(folder/'final.ew4save'),'commands':sha(folder/'commands.tsv'),
              'exchange':sha(folder/'exchanges.tsv'),'trajectory':sha(folder/'rounds.tsv')}
    assert all(not v[-1] for v in reviews[1:])
    ex=list(rows(folder,'experiment'))
    assert len(ex)==1
    cfg=ex[0]
    assert cfg['player_policy']==cfg['enemy_policy']=='enhanced' and cfg['steady']=='1' and cfg['tuning']=='standard'
    evidence['seed']=cfg['seed']
    evidence['advisor']=cfg['advisor_seed']
    evidence['seat']=int(cfg['seat'])
    evidence['domination']=int(cfg['domination'])
    totals=defaultdict(Counter)
    r=list(rows(folder,'rounds'))
    assert len(r)==9*32
    for i,v in enumerate(r):
        assert int(v['seat'])==i%32 and int(v['round'])==first_round+i//32
        assert v['focal_seat']==cfg['seat']
    target_events=[]
    for f in rows(folder,"exchanges"):
        if f['applied']!='1':continue
        actor,peer=int(f['seat']),int(f['defender'])
        if seat not in (actor,peer):continue
        k=peer if actor==seat else actor
        own=int(f['actor_loss'] if seat==actor else f['victim_loss'])
        other=int(f['victim_loss'] if seat==actor else f['actor_loss'])
        totals[k].update({'actions' if seat==actor else 'responses':1,'paid':own,'peer':other})
        if actor==seat and int(f['round'])==first_round:
            target_events.append([int(f[z]) for z in ('step','actor','target','victim','actor_loss','victim_loss')])
    evidence['contacts']=dict(totals)
    evidence['opening']=target_events
    evidence['states']={}
    for u in sorted({seat,*totals.keys()}):
        axes=("cities","units","strength","gold","industry","food")
        evidence['states'][u]={'country':r[u]['country'],'cuts':[[int(r[i*32+u][f]) for f in axes] for i in (0,1,4,8)]}
    return evidence,list(rows(folder,"commands")),cfg



def paired(x,dev,keys=None,place="paired"):
    trials={}
    originals={v[0]:Path(v[2])for v in (l.split(" ",2)for l in (x/"input-joint").read_text("utf8").splitlines())}
    for k in choose(dev) if keys is None else keys:
        v,w=dev[k]
        seat,rd=int(v['seat']),int(v['round'])
        logs=[]
        cmd=[]
        configs=[]
        for mode,item in enumerate((v,w)):
            folder=x/place/(k+'-'+str(mode))
            obs,commands,setup=effects(folder,seat,rd)
            assert obs['first'][3:5]==[int(item['choice']),int(item['nodes'])] and obs['first'][-1]==mode
            assert command(commands[0])==list(map(int,item['command'].split(',')[:6]))
            logs.append(obs)
            cmd.append(commands)
            configs.append(setup)
        assert configs[0]==configs[1]
        assert logs[0]['initial']==logs[1]['initial'] and v['input']==v['ready']==sha(originals[k])
        initial=originals[k].read_bytes()
        # V29 checkpoint serializes only the state. Positive save generation,
        # viewport, and trailing checksum are properties of the container.
        replay=(x/place/(k+'-0')/'initial.ew4save').read_bytes()
        assert int.from_bytes(initial[8:12],"little")==29 and initial[:12]==replay[:12]
        assert replay[-5]==0 and len(initial)-len(replay) in (0,12)
        skip=5+len(initial)-len(replay)
        assert initial[-skip]==int(skip==17) and initial[20:-skip]==replay[20:-5]
        result_hash=sha(originals[k])
        assert logs[0]['first'][5]==logs[1]['first'][5]
        assert logs[0]['states'][seat]['cuts'][0]==logs[1]['states'][seat]['cuts'][0]
        result={'saved':result_hash,'log':logs,'actor':seat,'round':rd,'difference':None}
        for i,(l,r) in enumerate(zip(*cmd)):
            if command(l)!=command(r) or l['round']!=r['round'] or l['delegated']!=r['delegated']:
                result['difference']=[i+1,command(l),command(r)]
                break
        else:
            assert len(cmd[0])==len(cmd[1])
            assert all(logs[0][j]==logs[1][j] for j in ['commands','exchange','trajectory','final'])
        trials[k]=result
    return trials


def validate_readout(path,mask):
    c=Counter()
    with path.open(encoding="utf8")as stream:
        for data,tr,pm,post,once in source(stream):
            diff,ref=reconstruct(data,tr,pm,post)
            c["openings"]+=1
            c["distinct"]+=once
            for idx,t in ref.items():
                before=data["line"][idx]
                p=post[idx]
                assert 0<=p.eligible==t[6]<=p.total
                prev=(before.count,before.iso,before.health,before.supply)
                expect=tuple(t[i]if bit&mask else prev[i] for i,bit in enumerate((2,2,1,4)))
                assert p.extra==p.count
                actual=(p.count,p.iso,p.health,p.supply)
                assert expect==actual,(data['k'],idx,prev,expect,actual)
                c["lines"]+=1
                for label,l,r in zip(("count","iso","health","supply"),prev,actual):
                    c[label]+=l!=r
    return c


def diffs(old,trial):
    c=Counter()
    changed=[]
    for k,v in trial.items():
        u=old[k]
        assert u['input']==v['input'] and u['ready']==v['ready'] and u['rng0']==v['rng0']
        for n in u:
            if u[n]!=v[n]:c[n]+=1
        c['total']+=1
        for label,row in zip(("prior","readout"),(u,v)):
            assert 0<=int(row["nodes"])<=96
            c[label]+=int(row["nodes"])
        if u['choice']!=v['choice'] or u["settled"]!=v["settled"]:
            changed.append([k,u['version'],int(u['choice']),int(v['choice']),
                            int(u['nodes']),int(v['nodes']),u['command']!=v['command']])
    return c,changed


def all_experiments(x):
    masks={"joint":3,"ratio":1,"condition":2,"supply":7}
    old=prior(x)
    fixed=samples260(x)
    result={}
    for name,mask in masks.items():
        data=after(x,name)
        assert set(data)==fixed[name]
        path=x/'shadow'/(name+'.tsv')
        total,dif=diffs(old,data)
        result[name]={'summary':total,'changes':dif,'account':digest(path),
                      'checks':validate_readout(path.with_suffix('.parts'),mask)}
    result["coupling"]={}
    for u,v in (('ratio','joint'),('joint','supply'),('condition','joint')):
        # Never fill unrun components with control outcomes. Compare
        # readouts on the intersection of the two actual runs.
        prev=after(x,u)
        comp={k:p for k,p in after(x,v).items()if k in prev}
        result["coupling"][u+"-"+v]=diffs(prev,comp)[0]
    result["pairs"]=paired(x,changes(old,after(x)))
    # Supplemental probes. One immediate divergence, one non-additive
    # readout. Kept separate from the prespecified four pairs.
    result["additional"]={}
    for name,key in [('joint','h305_19'),('ratio','h0-5_29')]:
        result["additional"][name]=paired(x,changes(old,after(x,name)),[key])[key]
    return result


if __name__=="__main__":
    print(json.dumps(all_experiments(Path(sys.argv[1])),indent=1,sort_keys=True,ensure_ascii=False))
