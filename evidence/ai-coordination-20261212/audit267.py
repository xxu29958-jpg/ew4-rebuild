"""Correlate changed inputs, candidate exposure, winners and command consequences."""
from collections import Counter,defaultdict
from pathlib import Path
import hashlib,json,shlex,struct,sys
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from oracle267 import lookup
from audit266 import charged,sha,scan,cases,rows

ARMS=('keep','take')


def controller(f):
    book={}
    for line in f.read_text('utf8').splitlines():
        k,*vals=line.split()
        if k=='@':
            label,d,seat,turn,state,rng,prompts=vals
            assert label not in book
            cmd=[]
            v=book[label]=dict(digest=d,who=[int(seat),int(turn)],state=state,rng=rng,actions=cmd,ticks=[],log=[])
        v['log'].append(line)
        if k=='$':
            nums=list(map(int,vals))
            assert nums[-1]==1
            cmd.append(nums)
        if k in ('!','~'):
            assert int(vals[0])==len(v['ticks'])+1
            v['ticks'].append(vals)
        if k=='=':
            assert int(vals[0])==len(v['ticks'])
            v['end']=vals
    return book


def decode(line):
    words=shlex.split(line)
    assert words[0]=='C'
    v=list(map(int,words[1:20]))
    slot,feasible,wide,paid=v[:4]
    marker=23+9*int(words[22])
    orders=[]
    count=int(words[marker])
    i=marker+1
    for _ in range(count):
        j=i+11+int(words[i+10])
        end=j+1+2*int(words[j])
        orders.append(list(map(int,words[i:end])))
        i=end
    return dict(slot=slot,paid=paid,visits=v[4],value=v[13],base=v[12],exposure=v[3:12],admissible=feasible,
                label=words[20],wide=wide,plan=[words[22:marker],orders],metrics=v[12:])


def parse(folder,name):
    p=folder/(name+'.out')
    charge=charged(p)
    raw=p.with_suffix('.out.stderr').read_bytes()
    original=b''.join(line for line in raw.splitlines(True) if line[:2]in (b'F ',b'U ',b'W ',b'P ',b'C '))
    if folder.name=='keep':
        prev=folder.parent.parent/'heads266/asked'/p.name
        assert original==prev.with_suffix('.out.stderr').read_bytes()and charge['sha']==sha(prev)
    s=scan(original)
    public=Counter(s['calls'])
    public['paid']=s['nodes']
    log=iter(raw.decode('utf8').splitlines())
    seen=0
    orders=[]
    cache={}
    actual=[]
    events=[]
    seat=None
    redirects=[]
    for line in log:
        tag,*words=line.split()
        if tag=='T':
            t=list(map(int,words))
            public['advance']+=1
            if seat is None:seat=t[:2]
            assert seat==t[:2]
            if t[4]!=t[5]:
                seen+=1
                redirects.append(lookup(log,t,cache,seen,folder.name=='take',public))
            events.append(['T',t])
        elif tag=='F':
            actual.append(words)
            events.append(['F',words])
        elif tag in ('U','W'):continue
        else:
            assert tag=='P'
            head=list(map(int,words))
            assert seat in (None,head[:2])
            seat,cycle,budget,paid,kind,picked,n,ref=head[:8]
            candidates=[decode(next(log))for _ in range(n)]
            assert [c['slot']for c in candidates]==list(range(n))
            assert sum(c['paid']for c in candidates)==paid
            assert 0<=picked<n and budget==96 and candidates[picked]['admissible']
            public['with_redirect']+=int(bool(redirects))
            public['with_change']+=int(any(q[8:10]!=q[10:12]for q in redirects))
            orders.append(dict(identity=head[:2],winner=picked,c=candidates,raw=head,retarget=redirects,
                               f=actual,events=events))
            seat,cache,actual,events,redirects=None,{},[],[],[]
    assert not cache and not actual and not events
    assert len(orders)==public['P']
    return dict(bill=charge,n=public),orders


def fp(i):
    return struct.unpack('>f',bytes.fromhex(i))[0]


def delta(a,b):
    assert a['identity']==b['identity']
    ca,cb=a['c'],b['c']
    out=Counter()
    for field in ['label','plan','exposure','metrics','admissible','wide','paid','base','value']:
        out[field]=sum(v[field]!=w[field]for v,w in zip(ca,cb))
    out['winner']=int(a['winner']!=b['winner'])
    out['action']=int(ca[a['winner']]['plan']!=cb[b['winner']]['plan'])
    out['roster']=int(len(ca)!=len(cb)or out['plan']>0 or out['label']>0)
    out['size']=int(len(ca)!=len(cb))
    out['paid_delta']=b['raw'][3]-a['raw'][3]
    out['first_affected']=int(a['events']!=b['events'])
    out['changed_screen']=int(a['raw']!=b['raw'])
    changed=None
    for j,(u,v) in enumerate(zip(a['events'],b['events'])):
        if u==v:continue
        if u[0]==v[0]=='F':
            s,t=u[1],v[1]
            dif=[i for i in range(26)if s[i]!=t[i]]
            if dif and set(dif)<={7,10}:
                out['isolated']=1
                out['reads']=int(s[26:]!=t[26:])
                get=lambda z:[round(fp(z[7])*100),round(fp(z[10])*6)]
                pair=get(s)+get(t)
                matching=[q for q in a['retarget'] if q[8:12]==pair and q in b['retarget']]
                out['backed']=int(bool(matching))
                changed=[j,pair,matching[0][:8]if matching else None,s[26:],t[26:]]
        break
    return out,changed


def pair_trees(left,right):
    total=Counter()
    records=[]
    for z,w in zip(left,right):
        if z['identity']!=w['identity']:break
        p,first=delta(z,w)
        total.update(p)
        total.update(common_labels=1,value_pulses=int(bool(p['value'])),exposure_pulses=int(bool(p['exposure'])))
        winners=[i['winner']for i in (z,w)]
        records.append(dict(n=p,first=first,seat=z['identity'],picked=winners,
                paid=[i['raw'][3]for i in (z,w)],size=[len(i['c']) for i in (z,w)],
                selected=[[i['c'][q][k]for k in ('label','paid','base','value')]for i,q in zip((z,w),winners)]))
    return dict(n=total,rows=records)


def align(book,trees):
    items=list(book)
    def forward(names,roots):
        it=iter(names)
        return [next(k for k in it if book[k]['who']==t['identity']) for t in roots]
    solution=forward(items,trees)
    assert forward(reversed(items),reversed(trees))==solution[::-1]
    return solution


def first(a,b):
    for j in range(max(len(a),len(b))):
        before=a[j]if j<len(a)else None
        after=b[j]if j<len(b)else None
        if before!=after:return [j+1,before,after]
    return None


def demand(q):
    return [int(q[k]) if q[k].removeprefix('-').isdigit()else q[k]for k in
            'round seat kind source target card offer delegated'.split()]


def source_pairs(x):
    items={}
    for raw in (x.parent/'full265/inputs').read_text('utf8').splitlines():
        key,d,p=raw.split(' ',2)
        assert sha(Path(p))==d and key not in items
        items[key]=d
    assert len(items)==len(set(items.values()))==45
    return items

def risk(samples,rule):
    lam,turn,info,cap=rule
    obs=len(samples)
    mean=int(sum(samples)/obs)
    low=int(sum(min(4,obs-4*j)*v for j,v in enumerate(sorted(samples))if 4*j<obs)/obs)
    mix=mean+lam*(low-mean)if mean*low>0 else mean*(1-lam)+low*lam
    total=int(mix+0.5 if mix>=0 else mix-0.5)-turn+min(info,cap)
    return [total,mean,low]


def paid(folder,book,trees):
    p=folder/'marginal.out'
    cuts=controller(p)
    assert all(book[k]==cuts[k]for k in cuts)
    queue=iter(cuts)
    report={}
    charges=Counter()
    rules={}
    trials=[]
    valid=set()
    cursor=0
    rest=[]
    for raw in p.with_suffix('.out.stderr').read_text('utf8').splitlines():
        k,*nums=raw.split()
        if k=='V':
            mode,j,d,b,e,cap,reuse,z,ok,shared,parts,steps=map(int,nums)
            assert b==cursor and b<=e<=cap<=96 and (shared==-1 or (b==e and 0<=shared!=j and ok))
            if shared>=0:
                assert any(q[:5]==[mode,shared,d,z,1]for q in trials)
            cursor=e
            charges[j]+=e-b
            trials.append([mode,j,d,z,ok,e-b,shared,reuse,parts,steps])
        if k=='B':
            mode,d,width,ok=map(int,nums)
            if ok:
                assert len({v[1]for v in trials if v[0]==mode and v[2]==d and v[4]})==width
                valid.add((mode,d))
        if k=='R':rules[int(nums[0])]=[float(nums[1]),*map(int,nums[2:])]
        if k=='P':
            label=next(queue)
            q=trees[label]
            assert list(map(int,nums))==q['raw'] and cursor==q['raw'][3]
            assert len(q['c'])==len(rules) and all(charges[c['slot']]==c['paid']for c in q['c'])
            basis=4 if q['raw'][4]==2 else 2
            finals=q['raw'][33:]
            data={}
            for slot in finals:
                c=q['c'][slot]
                assert c['exposure'][6]==4 and c['metrics'][-1]==rules[slot][1]
                data[slot]=[v[3]for v in trials if v[0]==basis and v[1]==slot and v[4]and
                            (basis==2 or (basis,v[2])in valid)]
                assert len(data[slot])==c['exposure'][7]
                assert risk(data[slot],rules[slot])==c['metrics'][1:4],(label,slot,c['metrics'],data[slot])
            report[label]=dict(basis=basis,finals=finals,rules=rules,values=data,trials=trials,valid=sorted(valid))
            rules={}
            charges=Counter()
            trials=[]
            valid=set()
            cursor=0
            rest=q['c'][:]
        if k=='C':assert decode(raw)==rest.pop(0)
    assert not rest and set(report)==set(cuts)
    return report,charged(p)


def intersect(a,b):
    assert a['basis']==b['basis'] and a['rules']==b['rules']
    same=sorted(set(a['values'])&set(b['values']))
    assert same
    if a['basis']==2:
        paths=[[v for v in item['trials']if v[0]==2]for item in (a,b)]
        matched=[]
        for l,r in zip(*paths):
            if l[:3]!=r[:3] or not l[4]or not r[4]:break
            matched.append([l[1],l[2],l[3],r[3]])
        cells=[{i:[v[j]for v in matched if v[0]==i]for i in same}for j in (2,3)]
    else:
        h=min(len(t['values'][j])for t in (a,b)for j in same)
        assert all({(4,i)for i in range(h)}.issubset(item['valid']) for item in (a,b))
        cells=[{j:item['values'][j][:h]for j in same} for item in (a,b)]
    return [[j,len(cells[0][j]),risk(cells[0][j],a['rules'][j])[0],risk(cells[1][j],a['rules'][j])[0]]for j in same]

def follow(x,fork,k,actor,snapshot,before,initial,seed):
    d=x/fork/'baseline'
    loc=d/k
    log=d/(k+'.out')
    cert=json.loads((d/(k+'.proof')).read_bytes())
    assert cert['before']==initial and cert['engine']==sha(d/'follow.exe')
    assert len(cert['record'])==17 and cert['record']=={f.name:sha(f)for f in loc.iterdir()}
    assert cert['summary']==json.loads(log.read_bytes())and cert['summary']['player_won']is None
    assert int((loc/'steps.txt').read_text())==cert['summary']['steps']
    cost=charged(log)
    config,=rows(loc/'experiment.tsv')
    assert int(config['domination'])==int(k!='alt201') and config['steady']=='1' and int(config['advisor_seed'])==seed
    assert config['tuning']=='standard' and config['player_policy']==config['enemy_policy']=='enhanced'
    commands=rows(loc/'commands.tsv')
    begin=rows(loc/'rounds.tsv')
    start=int(begin[0]['round'])
    assert len(begin)==160 and int(config['observation_rounds'])==start+3
    assert all(int(row['seat'])==j%32 and int(row['round'])==start+j//32 and row['focal_seat']==config['seat']
               for j,row in enumerate(begin))
    assert int(begin[-1]['round'])==cert['summary']['round']
    if before:
        assert [c for c in commands if int(c['step'])<=len(before['ticks'])]==commands[:len(before['actions'])]
        assert [[int(v['step']),*demand(v)[2:7]]for v in commands[:len(before['actions'])]]==[
                [v[0],*v[2:7]]for v in before['actions']]
    else:
        assert snapshot==commands[:len(snapshot)]
        assert begin[:64]==rows(x/fork/k/'rounds.tsv')
    loss=defaultdict(Counter)
    for v in rows(loc/'exchanges.tsv'):
        if int(v['applied'])==0:continue
        i,j=int(v['seat']),int(v['defender'])
        if actor not in (i,j):continue
        outgoing,incoming=int(v['victim_loss']),int(v['actor_loss'])
        if actor==j:outgoing,incoming=incoming,outgoing
        assert i!=j
        loss[begin[j if i==actor else i]['country']].update(dealt=outgoing,lost=incoming,n=1)
    def stock(q):
        return [int(q[w])for w in ('cities','ports','units','strength','gold','industry','food','units_created','units_removed')]
    end={v['country']:stock(v)for v in begin[-32:]}
    hands=[demand(v) for v in commands]
    which=begin[actor]['country']
    result=dict(global_mode=int(config['domination']),actor=which,stock=[stock(q)for q in begin[actor::32]],direct=loss,
            sum=[sum(q[w]for q in loss.values())for w in ('lost','dealt')],
            costs=cost,seed=int(config['seed']),player=int(config['seat']),normal=cert['record']['initial.ew4save'],
            commands=len(commands),steps=cert['summary']['steps'],end=cert['record']['final.ew4save'],
            proof=sha(d/(k+'.proof')))
    return result,hands,end,config,begin[:32]


def continue_pair(x,k,actor,books,first_leg,initial,seed):
    data=[follow(x,m,k,actor,c,b.get(k),initial,seed)for b,c,m in zip(books,first_leg,ARMS)]
    (before,u,final,a,s),(after,v,other,b,t)=data
    assert before['normal']==after['normal']and (before['normal']==initial or k=='alt201')
    assert a==b and s==t and len(other)==len(final)==32
    q=first(u,v)
    assert q and q[1][1]==q[2][1]==actor
    return dict(before=before,after=after,initial=initial,fork=q,
                opponents={w:[final[w],other[w]]for w in sorted(set(before['direct'])|set(after['direct']))})


def run(x):
    sources=source_pairs(x)
    records=[controller(x/m/'seat.out')for m in ARMS]
    assert all(list(r)==list(sources)for r in records)
    for s,t in zip(*[r.values() for r in records]):
        assert all(s[k]==t[k]for k in ('rng','who','digest','state'))
    starts=cases(x.parent/'rc246')
    assert not set(sources.values())&{s[2]for s in starts.values()}
    sample={}
    account=[]
    for arm in ARMS:
        account.append(list(map(int,(x/arm/'baseline/accounting').read_text('utf8').split())))
    changed={}
    pairs={}
    for k in ['seat',*starts]:
        (p,left),(q,right)=[parse(x/m,k)for m in ARMS]
        diff=pair_trees(left,right)
        assert len(left)==len(right)==len(diff['rows'])
        if k=='seat':
            keys=align(records[0],left)
            assert keys==align(records[1],right)
            for counts,book in zip([p,q],records):
                counts['n'].update(actions=sum(len(v['actions'])for v in book.values()),
                                   ticks=sum(len(v['ticks'])for v in book.values()))
            (d,bc),(e,ac)=[paid(x/m,book,dict(zip(keys,y)))for m,book,y in zip(ARMS,records,[left,right])]
            assert d.keys()==e.keys()
            for key,digest in sources.items():
                a,b=[book[key]for book in records]
                assert a['digest']==digest
                if key in keys:
                    t=diff['rows'][keys.index(key)]
                    assert (key in d)==bool(t['n']['action'])
                if a['log']==b['log']:continue
                actor=a['who'][0]
                j=first([v[2:7]for v in a['actions']],[v[2:7]for v in b['actions']])
                assert j is not None and key in d
                paid_pair=[d[key],e[key]]
                for path in paid_pair:
                    assert path['valid']or path['basis']==2
                common=intersect(d[key],e[key])
                for path in paid_pair:
                    path['valid']=[list(v)for v in path['valid']]
                    for field in ('rules','values'):path[field]={str(i):a for i,a in path[field].items()}
                changed[key]=dict(pay=paid_pair,common=common,label=keys.index(key),first=j)
                pairs[key]=continue_pair(x,key,actor,records,[None,None],digest,615)
                assert [pairs[key]['fork'][0],*[v[2:7]for v in pairs[key]['fork'][1:]]]==j
            assert set(changed)==set(d)
            marg=[bc,ac]
            row=dict(same_files=45-len(changed))
        else:
            earlier=[]
            digest=starts[k][2]
            finals=[]
            for m,counts in zip(ARMS,[p,q]):
                d=x/m/k
                assert sha(d/'initial.ew4save')==digest and len(list(d.iterdir()))==17
                header,=rows(d/'experiment.tsv')
                assert header['player_policy']==header['enemy_policy']=='enhanced'and header['tuning']=='standard'
                assert header['domination']==header['steady']=='1'and int(header['advisor_seed'])==starts[k][1]
                commands=rows(d/'commands.tsv')
                earlier.append(commands)
                counts['n'].update(actions=len(commands),ticks=json.loads((x/m/(k+'.out')).read_bytes())['steps'])
                finals.append(sha(d/'final.ew4save'))
            v=first(*[[demand(w)for w in cmds]for cmds in earlier])
            row=dict(initial=digest,end_equal=finals[0]==finals[1],fork=v)
            if v:
                actor=v[1][1]
                pairs[k]=continue_pair(x,k,actor,records,earlier,digest,starts[k][1])
                assert pairs[k]['fork']==v
        sample[k]=dict(**row,before=p,after=q,delta=diff['n'])
        if k=='seat':sample[k]['rows']=diff['rows']
    sums=[]
    for key in ('before','after'):
        agg=Counter()
        for group in sample.values():agg.update(group[key]['n'])
        agg['max_entries']=max(q[key]['n']['max_entries']for q in sample.values())
        sums.append(agg)
    return dict(sample=sample,totals=sums,changed=changed,pairs=pairs,charges=marg,sizes=account,
            binaries={z:sha(x/'diagnostic'/z)for z in ['controller.exe','cycle.exe','marginal.exe']}|
                     {m:sha(x/m/'baseline/follow.exe')for m in ARMS})


if __name__=='__main__':print(json.dumps(run(Path(sys.argv[1])),sort_keys=True,separators=(',',':')))
