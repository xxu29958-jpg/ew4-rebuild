"""Count what was priced and what could be observed by the lower consumer."""
from collections import Counter,defaultdict
from pathlib import Path
import hashlib,json,sys
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from audit267 import charged,controller,decode,demand,first,risk,rows,sha


def observations(lines,controller_record):
    saw={}
    added=defaultdict(Counter)
    last=defaultdict(Counter)
    at_k=defaultdict(Counter)
    ids=[]
    used=[]
    writes=[]
    plan_tick=0
    for line in lines:
        tag,*words=line.split()
        if tag=='K':
            tick,owner=map(int,words)
            assert owner==controller_record['who'][0]and tick==plan_tick
            assert len(used)<=len(ids) and ids[-1]==tick
            used.append(tick)
            for key,measure in writes:at_k[key].update(measure)
            writes=[]
        if tag not in ('M','N','E'):continue
        tick,owner,total,n,*v=map(int,words)
        assert len(v)==4*n and owner==controller_record['who'][0]
        assert 1<=tick<=len(controller_record['ticks'])
        assert sum(v[1::4])==total and len(set(v[::4]))==n
        if tag=='M':
            ids.append(tick)
            plan_tick=tick
            writes=[]
        if tag=='E':assert tick==len(controller_record['ticks'])
        for i in range(0,len(v),4):
            where,offered,fresh,foes=v[i:i+4]
            assert 0<=foes<=fresh<=offered
            if tag=='N':
                assert offered==fresh and where not in saw
                saw[where]=[fresh,foes]
            if tag=='M':
                row=dict(new=fresh,hostile=foes)
                added[where].update(row)
                writes.append((where,row))
            if tag=='E':
                last[where].update(new=fresh,hostile=foes)
    return dict(start=saw,opportunity=added,belief=at_k,end=last,m=ids,k=used)


def audit_record(body,game):
    lines=body.splitlines()
    k,who=lines[0].split()
    assert int(who)==game['who'][0]
    lines=lines[1:]
    count=Counter(starts=1,steps=len(game['ticks']),commands=len(game['actions']))
    if not lines:return count,[],None
    assert lines[0][:2]=='N 'and lines[-1][:2]=='E '
    stream=observations(lines,game)
    count.update(roots=1,menu_calls=len(stream['m']),belief_calls=len(stream['k']))
    observed=[]
    info=defaultdict(list)
    policies=[]
    ledger={}
    world={}
    attempts=[]
    panels=[]
    rate=Counter()
    cursor=0
    head=None
    for raw in lines:
        tag,*tokens=raw.split()
        if tag in ('E','M','K'):continue
        observed.append(raw)
        if tag=='N':continue
        if tag=='L':
            where,reliability,threat,estimate,site,seen,deviation,uncertainty,original=map(int,tokens)
            assert 0<=reliability==original<=100 and where not in world
            world[where]=[reliability,threat,estimate,site,seen,deviation,uncertainty]
        elif tag=='I':
            slot,sector,mission,target,active,n,grant,advance,visible=map(int,tokens)
            assert advance==(mission==0) and visible in (0,1)
            assert active==int(sector in world and bool(n or advance))
            assert grant==((100-world[sector][0])//10 if active else 0)
            info[slot].append((sector,mission,target,n,grant,visible))
        elif tag=='R':
            slot,lam,cost,raw,cap=tokens
            j=int(slot)
            assert j not in ledger and int(raw)==sum(q[4]for q in info[j])
            ledger[j]=[float(lam),int(cost),int(raw),int(cap)]
        elif tag=='V':
            v=list(map(int,tokens))
            phase,slot,draw,begin,end,limit,reuse,value,ok,src,leaves,saved=v
            assert begin==cursor and begin<=end<=limit<=96
            if src>=0:
                assert begin==end and any(z[0]==phase and z[1]==src and z[2]==draw and z[7]==value and z[8]for z in attempts)
            attempts.append(v)
            rate[slot]+=end-begin
            cursor=end
        elif tag=='B':
            phase,draw,size,done=map(int,tokens)
            if done:assert len({v[1]for v in attempts if v[0]==phase and v[2]==draw and v[8]})==size
            panels.append((phase,draw,size,done))
        elif tag=='P':
            assert head is None
            head=list(map(int,tokens))
        else:
            assert tag=='C' and head
            item=decode(raw)
            j=len(policies)
            assert item['slot']==j and item['paid']==rate[j]
            assert len(item['plan'][1])==len(info[j])
            for row,z in zip(item['plan'][1],info[j]):
                assert row[:3]==list(z[:3])and row[10]==z[3]
            policies.append(item)
    assert head and head[:2]==game['who']and head[2]==96 and head[3]==cursor<=96
    chosen,n=head[5:7]
    finalists=head[33:]
    assert n==len(policies)==len(ledger)
    assert len(set(finalists))==len(finalists)==head[32] and chosen in finalists
    marks={i:min(ledger[i][2:])for i in finalists}
    assert all(ledger[i][3]==18 for i in finalists)
    count.update(nominees=n,finalists=len(finalists),paid=cursor,trials=len(attempts),
                 shared=int(head[4]==2),tree=int(head[4]==1))
    raw_score={}
    for i in finalists:
        c=policies[i]
        score,worst_mean,tail=c['metrics'][1:4]
        assert ledger[i][1]==c['metrics'][-1]
        lam,fee,credit,cap=ledger[i]
        weighted=worst_mean+lam*(tail-worst_mean) if worst_mean*tail>0 else worst_mean*(1-lam)+tail*lam
        computed=int(weighted+0.5 if weighted>=0 else weighted-0.5)-fee+min(credit,cap)
        assert score==computed,(score,computed,c['metrics'],i)
        raw_score[i]=score-marks[i]
    assert policies[chosen]['value']==max(policies[i]['value']for i in finalists)
    shift=max(raw_score.values())-raw_score[chosen]
    count.update(unequal=int(len(set(marks.values()))>1),strict=int(shift>0),strict_margin=shift,
                 tie_if_separated=int(not shift and list(raw_score.values()).count(raw_score[chosen])>1),
                 positive=int(marks[chosen]>0),capped=int(ledger[chosen][2]>18),
                 raw=ledger[chosen][2],post_cap=marks[chosen])
    targeted=[z for z in info[chosen]if z[4]>0]
    assert len({v[0]for v in targeted})==len(targeted)
    sums=Counter()
    for sector,mission,target,nres,points,seen in targeted:
        line=world[sector]
        proposal=stream['opportunity'][sector]
        acknowledged=stream['belief'][sector]
        after=stream['end'][sector]
        sums.update(proposal)
        count.update(positive_orders=1,empty_proxy=int(line[1]<=0 and line[3]<=0),visible_target=seen,
                     advance=int(mission==0),only_reserves=int(mission!=0),max_quote=int(points==10),
                     without_new=int(proposal['new']==0),without_hostile=int(proposal['hostile']==0),
                     without_belief=int(acknowledged['new']==0),
                     only_at_exit=int(not proposal['new']and after['new']>0),
                     only_contact_at_exit=int(not proposal['hostile']and after['hostile']>0),
                     opportunity_cells=proposal['new'],opportunity_occupied=proposal['hostile'])
    if targeted:
        count.update(no_new=int(not sums['new']),no_contact=int(not sums['hostile']))
    if shift:count.update(strict_no_new=int(not sums['new']),strict_no_contact=int(not sums['hostile']))
    selected=dict(basis=head[4],price=marks[chosen],sensitivity=shift,selected=chosen,
                  new=sums['new'],occupied=sums['hostile'],commands=count['commands'],paid=cursor,
                  rivals=sorted([[i,policies[i]['value'],marks[i]]for i in finalists]))
    return count,observed,selected


def measure(x,name,muted):
    path=x/'readback'/(name+('-mute'if muted else '')+'.out')
    logs=controller(path)
    runs={}
    for block in path.with_suffix('.out.stderr').read_text('utf8').split('@ ')[1:]:
        k=block.split()[0]
        assert k not in runs
        runs[k]=audit_record(block,logs[k])
    assert list(runs)==list(logs)
    charge=charged(path)
    return logs,runs,charge

def input_book(x,name):
    source=x.parent/'full265/inputs' if name=='pilot'else x/'readback/hold.in'
    contents=[z.split(' ',2)for z in source.read_text('utf8').splitlines()]
    assert len(contents)==len({k for k,d,p in contents})==len({d for k,d,p in contents})
    assert all(sha(Path(p))==d for k,d,p in contents)
    return {k:(d,Path(p))for k,d,p in contents}


def causes(logs,runs,key):
    a,b=[book[key]for book in logs]
    assert all(a[j]==b[j]for j in ('who','state','digest','rng'))
    l,r=[v[key] for v in runs]
    # Entire national observation, exposure, candidates, plan and risk
    # entries, including the ledger of incomplete attempts, unchanged.
    assert l[1]==r[1]
    if l[2]is not None:
        assert (l[2]['price'],l[2]['selected'])==(r[2]['price'],r[2]['selected'])
    one=first([v[2:7]for v in a['actions']],[v[2:7]for v in b['actions']])
    return dict(log=int(a['log']!=b['log']),state=int(a['end'][3]!=b['end'][3]),
                first=one,start=a['who'],decisions=[l[2],r[2]])


def scope(x,name):
    src=input_book(x,name)
    worlds=[measure(x,name,mode)for mode in (False,True)]
    games,runs,charges=list(zip(*worlds))
    for book in games:
        assert list(book)==list(src)
        assert all(book[k]['digest']==src[k][0]for k in src)
    agg=[Counter(),Counter()]
    events=Counter()
    changes=[]
    distinct=set()
    for k,(d,p)in src.items():
        for counter,account in zip(agg,runs):counter.update(account[k][0])
        v=causes(games,runs,k)
        distinct.add(tuple(v['start']))
        events.update(shift=int(v['first']is not None),state=v['state'],log=v['log'])
        left,right=v['decisions']
        if left:
            events.update(report_delta=int(left['new']!=right['new']),
                     occupied_delta=int(left['occupied']!=right['occupied']))
        if v['first']is not None:changes.append(k)
    changes.sort(key=lambda key:src[key][0])
    events['groups']=len(distinct)
    if name=='pilot':
        base=x.parent/'axis267/take/seat.out'
        assert sha(base)==charges[0]['sha']
        menus=[v for v in base.with_suffix('.out.stderr').read_bytes().splitlines()if v[:2]in(b'P ',b'C ')]
        assert menus==[v for v in (x/'readback/pilot.out.stderr').read_bytes().splitlines()if v[:2]in(b'P ',b'C ')]
    return dict(aggregate=agg,observed=events,costs=list(charges)),games,runs,changes,distinct


def verify_campaign(x,name,k,log,original,seat,quiet):
    tag=name+('-quiet'if quiet else '-full')
    w=x/tag
    f=w/(k+'.out')
    d=w/k
    receipt=json.loads((w/(k+'.proof')).read_bytes())
    assert receipt['exe']==sha(x.parent/'axis267/take/baseline/follow.exe')
    assert receipt['seat']==seat and receipt['source']==log['digest']==sha(original)
    assert receipt['data']=={f.name:sha(f)for f in d.iterdir()if f.is_file()}
    summary=json.loads(f.read_bytes())
    assert receipt['summary']==summary and summary['steps']==int((d/'steps.txt').read_text())
    cost=charged(f)
    setup,=rows(d/'experiment.tsv')
    assert setup['player_policy']==setup['enemy_policy']=='enhanced'and setup['steady']=='1'
    assert int(setup['advisor_seed'])==268
    assert setup.pop('tuning')==receipt['tag']==('seat-ablate-active-recon='+str(seat)if quiet else'standard')
    if quiet:
        entry,=rows(d/'catalog-changes.tsv')
        assert entry=={'catalog_field':'ai_ablation.seat_active_recon','id':str(seat),
                       'level':'0','original':'0','candidate':'1'}
    else:assert not (d/'catalog-changes.tsv').exists()
    played=rows(d/'rounds.tsv')
    start=int(played[0]['round'])
    assert start==log['who'][1] and int(setup['observation_rounds'])==start+3
    assert all(int(r['seat'])==i%32 and r['focal_seat']==setup['seat']and int(r['round'])==start+i//32
               for i,r in enumerate(played))
    assert len(played)==160 or (len(played)%32==0 and summary['player_won']is not None)
    actions=rows(d/'commands.tsv')
    assert [[int(q['step']),*demand(q)[2:7]]for q in actions if int(q['step'])<=len(log['ticks'])]==[
            [v[0],*v[2:7]]for v in log['actions']]
    def summary_row(q):
        return [int(q[j]) for j in ('cities','ports','units','strength','gold','industry','food','units_created','units_removed')]
    exchange=defaultdict(Counter)
    for row in rows(d/'exchanges.tsv'):
        if row['applied']!='1':continue
        i,j=int(row['seat']),int(row['defender'])
        if seat not in (i,j):continue
        assert i!=j
        a,b=int(row['actor_loss']),int(row['victim_loss'])
        if j==seat:a,b=b,a
        exchange[played[i if seat==j else j]['country']].update(lost=a,dealt=b,count=1)
    end={q['country']:summary_row(q) for q in played[-32:]}
    payload=dict(time=cost,initial=receipt['data']['initial.ew4save'],final=receipt['data']['final.ew4save'],
                 last=summary,stock=[summary_row(v)for v in played[seat::32]],direct=exchange,
                 steps=summary['steps'],commands=len(actions),hash=sha(w/(k+'.proof')))
    return payload,setup,played[:32],end,[demand(q)for q in actions]


def interaction(x,name,k,books,runs):
    z=causes(books,runs,k)
    d,p=input_book(x,name)[k]
    seat=z['start'][0]
    data=[verify_campaign(x,name,k,b[k],p,seat,quiet) for b,quiet in zip(books,(False,True))]
    (a,c,s,u,g),(b,e,t,v,h)=data
    assert a['initial']==b['initial']and c==e and s==t
    event=first(g,h)
    assert event and event[1][1]==event[2][1]==seat
    assert [event[0],event[1][2:7],event[2][2:7]]==z['first']
    return dict(auxiliary=z['decisions'],normal=a,quiet=b,seat=seat,country=s[seat]['country'],
              seed=c['seed'],player=c['seat'],global_mode=c['domination'],divergence=event,
              other={w:[u[w],v[w]]for w in sorted(set(a['direct'])|set(b['direct']))})


def assemble(x):
    result={}
    groups=set()
    for name in ('pilot','hold'):
        report,books,entries,deltas,seen=scope(x,name)
        assert groups.isdisjoint(seen)
        groups.update(seen)
        cap=4 if name=='hold'else 2
        chosen=deltas[:cap]
        report['paths']=[interaction(x,name,k,books,entries)for k in chosen]
        result[name]=report
    return result
