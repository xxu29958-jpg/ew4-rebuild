"""Rebuild the sight-line, planning and authoritative command comparison from local pairs."""
import csv
from hashlib import sha256
import json
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("assertions required")


def sha(f):return sha256(f.read_bytes()).hexdigest()


def rows(p,tag):
    with (p/(tag+'.tsv')).open(encoding='utf8')as f:
        yield from csv.DictReader(f,delimiter='\t')


from collections import Counter,defaultdict,namedtuple
def num(x):
 try:return int(x)
 except:return x
events={k:namedtuple(k,l) for k,l in dict(
 S="sector n pri mission goal source origin worth prior best dist val belief want price hidden capital home approaching key attack other second",
 M="sector mission site units best dist target speed march primary m1 second m2 key home force capable approaching",
 V="sector mission site line rid orig start force eta add land own able",
 C="id eligible nodes stage base cost total mean tail face reply goal response dest",
 D="id sector mission site priority money ind food made seen commander",U="id sector uid").items()}
def read(path):
 d=defaultdict(lambda:defaultdict(list))
 for l in path.read_text('utf8').splitlines():
  k,typ,*vals=l.split('\t')
  d[k][typ].append(events[typ](*map(num,vals)))
 return d


def binding(p,i):
    return tuple(sorted(d[1:]+(tuple(u.uid for u in p['U']if u.id==i and u.sector==d.sector),)
                        for d in p['D'] if d.id==i))


def bill(f):
    b=json.loads(Path(str(f)+'.bill').read_text("utf8"))
    err=Path(str(f)+'.stderr')
    assert b['code']==0 and b['peak']>0 and b['ns']>0 and b['sha']==sha(f)
    assert err.stat().st_size==b['stderr'] and err.read_text("utf8").split() in ([],["peak",str(b['peak'])])
    return b


def without_time(row):
    return {k:v for k,v in row.items() if k!='ns'}


def screen(x):
    meta={'groups':{},'units':{},'exposure':{},'subset':{},'applied':{}}
    tracked={}
    use=set()
    full=set()
    ids=set()
    for tag in ('audit','fresh','held','core'):
        folders=(x/'initial',x/'bound')
        data=[read(f/(tag+'.parts'))for f in folders]
        raw=[list(rows(f,tag))for f in folders]
        totals=Counter()
        runs=[]
        for f,d in zip(folders,data):
            b=bill(f/(tag+'.tsv'))
            b['events']=sha(f/(tag+'.parts'))
            runs.append(b)
        meta['units'][tag]=runs
        for l,r in zip(*raw,strict=True):
            k=l['key']
            assert k not in ids and l['input'] not in full
            ids.add(k)
            full.add(l['input'])
            assert all(l[col]==r[col] for col in ('key','input','version','ready','round','seat','prompts','rng0','rng1','rng2'))
            a,b=(e.pop(k) for e in data)
            totals['cuts']+=1
            for t,h,v in zip(('old','new'),(l,r),(a,b)):
                n=int(h['nodes'])
                assert 0<=n<=96 and n==sum(z.nodes for z in v['C'])
                assert len(v['C'])==int(h['candidates'])==len({z.id for z in v['C']})
                assert any(z.id==int(h['choice']) and z.eligible for z in v['C'])
                assert h['applied']==('-1' if h['command']=='-' else '1')
                totals[t+'_nodes']+=n
                totals[t+'_roots']+=len(v['C'])
                totals[t+'_commands']+=int(h['applied']=='1')
            assert len(a['S'])==len({s.sector for s in a['S']})
            affected=promoted=False
            for s,t in zip(a['S'],b['S'],strict=True):
                assert (s.dist,s.val,s.belief)==(s.origin,s.worth,s.prior)
                assert (t.dist,t.val,t.belief)==(t.want,t.price,t.hidden)
                assert t==s._replace(dist=s.want,val=s.price,belief=s.hidden)
                totals['sectors']+=1
                totals['split']+=int(t.n==2)
                if s.best==s.source:
                    assert s==t
                    continue
                assert s.n==2 and s.mission==0 and s.best==s.goal==s.attack
                promoted=True
                totals['promoted']+=1
                if s==t:continue
                affected=True
                totals['stale']+=1
                for i,(x0,x1) in enumerate(zip((s.dist,s.val,s.belief),(s.want,s.price,s.hidden))):
                    totals[('distance','value','prior')[i]]+=int(x0!=x1)
            if promoted:use.add(k)
            if not affected:
                assert a==b and without_time(l)==without_time(r),k
            totals['changed_facts']+=int(affected)
            has_change=False
            for t,v in zip(('old','new'),(a,b)):
                facts={s.sector:s for s in v['S']}
                for m in v['M']:
                    s=facts[m.sector]
                    assert m.dist==s.dist and m.best==s.best
                    if m.site==s.best and s.best>=0:
                        assert m.target==s.dist
                        assert m.march==max(1,(m.target+m.speed-1)//m.speed)
                        if t=='old' and m.dist!=s.want:
                            totals['uses']+=1
                            if m.march!=max(1,(s.want+m.speed-1)//m.speed):
                                totals['march']+=1
                                has_change=True
            totals['march_cuts']+=int(has_change)
            if a['C']!=b['C']:totals['traces']+=1
            if l['plans']!=r['plans']:totals['plans']+=1
            if l['choice']!=r['choice']:totals['slots']+=1
            if l['command']!=r['command']:totals['command']+=1
            if a['D']!=b['D'] or a['U']!=b['U']:
                totals['pools']+=1
                sets=[set(binding(v,z.id) for z in v['C']) for v in (a,b)]
                # Projection ignores lead axis, surge and departure metadata.
                meta['exposure'][k]=[len(a['C']),len(b['C']),len(sets[0]),len(sets[1]),len(set.intersection(*sets))]
            before,after=(binding(v,int(h['choice'])) for v,h in ((a,l),(b,r)))
            if l['choice']!=r['choice'] or before!=after:
                totals['order']+=int(before!=after)
            if l['planned']!=r['planned']:
                totals['saved']+=1
                assert l['settled']!=r['settled'] and before!=after
                meta['applied'][k]={'round':int(l['round']),'actor':int(l['seat']),
                       'action':[l['command'],r['command']],
                       'slots':[int(l['choice']),int(r['choice'])],
                       'old':[d for d in before if d not in after], 'new':[d for d in after if d not in before]}
            else:
                assert before==after and l['settled']==r['settled']
            tracked[k]=(l,r)
        assert not any(data)
        meta['groups'][tag]=dict(totals)
    for bit in (0,1,2,4,7):
        q=list(rows(x/'parts','v'+str(bit)))
        assert {v['key']for v in q}==use and len(q)==len(use)
        totals=Counter()
        for a in q:
            l,r=tracked[a['key']]
            assert all(l[col]==a[col] for col in ('input','ready','rng0','rng1','rng2'))
            if bit==0 or bit==7:assert without_time(a)==without_time(l if bit==0 else r)
            for code,g in [('old',l),('new',r)]:
                for col in ('plans','choice','settled','command','candidates','nodes'):
                    totals[code+'_'+col]+=int(g[col]!=a[col])
            totals['spent']+=int(a['nodes'])
            assert int(a['nodes'])<=96
        meta['subset'][str(bit)]={'check':bill(x/'parts'/('v'+str(bit)+'.tsv')),'cuts':len(q),'count':dict(totals)}
    return meta,tracked

def command(row):
    return [int(row[k]) for k in ("kind","seat","source","target","card","offer")]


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


def verify_pairs(meta,tracked,x):
    for k,t in meta['applied'].items():
        logs=[]
        cmd=[]
        configs=[]
        for mode,l in enumerate(tracked[k]):
            path=x/'paired'/(k+'-'+str(mode))
            obs,commands,setup=effects(path,t['actor'],t['round'])
            assert obs['first'][3:5]==[int(l['choice']),int(l['nodes'])] and obs['first'][-1]==mode
            assert command(commands[0])==list(map(int,l['command'].split(',')[:6]))
            logs.append(obs)
            cmd.append(commands)
            configs.append(setup)
        assert configs[0]==configs[1]
        assert logs[0]['initial']==logs[1]['initial'] and logs[0]['first'][5]==logs[1]['first'][5]
        actor=t['actor']
        assert logs[0]['states'][actor]['cuts'][0]==logs[1]['states'][actor]['cuts'][0]
        t['log']=logs
        for i,(l,r) in enumerate(zip(*cmd)):
            if command(l)!=command(r) or l['round']!=r['round'] or l['delegated']!=r['delegated']:
                t['difference']=[i+1,command(l),command(r)]
                break
        else:raise ValueError("no differing authoritative command")


if __name__=="__main__":
    root=Path(sys.argv[1])
    result,rows_by_key=screen(root)
    verify_pairs(result,rows_by_key,root)
    print(json.dumps(result,indent=1,sort_keys=True,ensure_ascii=False))
