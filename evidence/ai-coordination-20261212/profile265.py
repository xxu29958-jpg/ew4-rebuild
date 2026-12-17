"""Module ownership, measured entries and a paired ablation of annotations."""
import ast,hashlib,json,re,sys
from collections import Counter,defaultdict
from pathlib import Path
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def consumers(root):
    src=root/'src'
    lib=sorted([p for d in ['search','algorithms']for p in (src/d).glob('*.hpp')])
    lab=sorted(p for p in (root/'tools/strategy_lab').glob('*.py')if p.name!='__init__.py')
    index={p:p.relative_to(src).as_posix()for p in lib}
    index.update({p:p.relative_to(root/'tools').as_posix()for p in lab})
    edges=defaultdict(set)
    for folder in ['src','tools','tests','examples']:
        for p in sorted((root/folder).rglob('*')):
            if p.suffix not in {'.hpp','.cpp','.py'} or not p.is_file():continue
            body=p.read_text('utf-8-sig')
            if p.suffix!='.py':
                for rel in re.findall(r'^\s*#\s*include\s*"([^"]+)"',body,re.M):
                    for target in [p.parent/rel,src/rel,src/'search'/rel,src/'algorithms'/rel]:
                        if target.is_file():
                            edges[target.resolve()].add(p)
                            break
                continue
            if 'strategy_lab' not in body or p in lab:continue
            refs=set()
            for node in ast.walk(ast.parse(body)):
                if isinstance(node,ast.ImportFrom):
                    refs.update([(node.module or '')+'.'+q.name for q in node.names])
                if isinstance(node,ast.Import):refs.update(q.name for q in node.names)
            for ref in refs:
                if m:=re.match(r'^(?:tools\.)?strategy_lab\.(\w+)',ref):
                    dep=root/'tools/strategy_lab'/(m[1]+'.py')
                    if dep in index:edges[dep].add(p)
    result={}
    for p,key in index.items():
        todo=[p]
        seen=set()
        while todo:
            node=todo.pop()
            if node in seen:continue
            seen.add(node)
            todo.extend(edges[node])
        name=lambda q:q.relative_to(root).as_posix()
        result[key]=dict(hash=sha(p),direct=sorted(name(q)for q in edges[p]),
                         units=sorted(name(q)for q in seen if q.parent==src/'rules' and q.suffix=='.cpp'))
    return result


def inventory(root,gc):
    origin=consumers(root)
    result={}
    for line in (here/'scope265.txt').read_text('utf8').splitlines():
        key,marker,source,output,role,limit=line.split('|')
        file=key+('.py'if key.startswith('strategy_lab/')else'.hpp')
        assert file not in result and file in origin
        entry=result[file]=origin[file]|dict(source=source,output=output,role=role,limit=limit)
        if file not in gc['files']:
            assert marker=='-'
            continue
        assert marker!='-' and entry['hash']==gc['files'][file]['hash']
        block=gc['files'][file]
        selected=[v for v in block['functions'] if v[0]==int(marker)]
        assert selected and entry['units']
        assert not any(k==file and n==int(marker) for _,k,n,_ in gc['rejected'])
        entry.update(line=int(marker),hits=sum(v[-1]for v in selected),
                     method=(root/'src'/file).read_text('utf8').splitlines()[int(marker)-1].strip())
    assert set(result)==set(origin)
    return result


def parse_panels(file):
    rows=[]
    for row in file.read_text('ascii').splitlines():
        k,*nums=row.split()
        nums=list(map(int,nums))
        if k=='P':
            assert len(nums)==32
            rows.append([nums[:8],[nums[8+4*j:12+4*j]for j in range(6)],[]])
        else:
            assert k=='C' and len(nums)==6
            rows[-1][-1].append(nums)
    return rows


def check_panels(rows):
    support=[0]*6
    priced=[0]*6
    changed=[0]*6
    costs=[0]*6
    per_root=[]
    for head,levels,offers in rows:
        nation,cycle,budget,paid,kind,chosen,size,reference=head
        assert 0<paid<=budget==96 and kind in (1,2) and len(levels)==6
        menu={v[0]:v for v in offers}
        assert len(menu)==len(offers) and chosen in menu and min(menu)>=0 and max(menu)<size
        assert menu[chosen][1]==max(v[1]for v in offers)
        if kind==1:
            assert reference==-1 and levels==[[0,0,0,-1]]*6 and all(v[-1]==-1 for v in offers)
            continue
        assert 0<=reference<size
        assert all(0<=v[-1]<=5 for v in offers)
        assert levels[0][-1]==chosen
        delta=[]
        for j,(value,weight,ties,slot)in enumerate(levels):
            members=[v for v in offers if v[-1]>=j]
            assert len(members)==weight
            if not members:
                assert [value,ties,slot]==[0,0,-1]
                continue
            assert value==max(v[1]for v in members)
            winners=[v[0] for v in members if v[1]==value]
            assert slot in winners and len(winners)==ties
            support[j]+=1
            if j:
                assert levels[j-1][0]>=value
                assert levels[j-1][1]>=weight
                change=levels[j-1][0]-value
                delta.append(change)
                priced[j]+=int(change>0)
                changed[j]+=int(levels[j-1][1]!=weight)
                costs[j]=max(costs[j],change)
        assert sum(delta)==levels[0][0]-levels[len(delta)][0]
        per_root.append([len(delta),sum(delta),max(delta,default=0)])
    return dict(roots=len(rows),shared=len(per_root),entries=sum(len(v[-1])for v in rows),
                paid=sum(v[0][3]for v in rows),support=support,strict_price=priced,
                narrowed=changed,largest=costs,priced_roots=sum(v[1]>0 for v in per_root),
                full_priced=sum(v[0]==5 and v[1]>0 for v in per_root))

def measured(base):
    a=base/'source'
    gc=json.loads((base/'gcov.json').read_text('utf8'))
    cross=json.loads((base/'cross3.log').read_text('utf8'))
    out={}
    for target in ('tracked','drop0.out','drop1.out','gcov2.log','cross3.log'):
        body=base/target
        bill=json.loads((base/(target+'.bill')).read_text('utf8'))
        assert bill['code']==0 and bill['sha']==sha(body)
        err=base/(target+'.stderr')
        assert bill['stderr']==err.stat().st_size
        if target.startswith('drop'):assert bill['stderr']>0
        else:assert not bill['stderr']
        out[target]=bill|dict(errors=sha(err))
    full=(base/'tracked').read_bytes()
    assert all(full==(base/n).read_bytes()for n in ('drop0.out','drop1.out','reference'))
    assert (base/'drop0.out.stderr').read_bytes()==(base/'drop1.out.stderr').read_bytes()
    across=base.parent/'rest264/rest'
    prior=b''
    for name in ('pilot','retained'):
        ref=across/(name+'.trace')
        assert sha(ref)==json.loads((across/(name+'.proof')).read_text('utf8'))['log']
        prior+=b''.join(l for l in ref.read_bytes().splitlines(True)if l[:2]in [b'@ ',b'! ',b'$ ',b'~ ',b'= '])
    assert prior==full
    rows=[l.split()for l in full.decode('ascii').splitlines()]
    groups=[v[1]for v in rows if v[0]=='@']
    assert len(groups)==len(set(groups))
    assert all(v[-1]=='1'for v in rows if v[0]=='$')
    assert [v[1]for v in rows if v[0]=='@']==[l.split()[0]for l in (base/'inputs').read_text().splitlines()]
    items=Counter(v[0]for v in rows)
    panels=parse_panels(base/'drop0.out.stderr')
    usage=inventory(a,gc)
    markers={}
    chain={}
    for row in """theater_visibility 27 51 129
theater_belief 41 251
theater_belief_propagation 12
theater_joint_tree 28 102 179 943 1132 1143 1249
theater_scsa 22
theater_forward_state 44 98 339 370 536
theater_forward_model 128 577
theater_ismcts 146 326 451
calibrated_combat_model 26
ai_plan 24 52 207 224 427
ai_garrison 159 210
ai_front_economy 21 96 158 202
ai_production_plan 299 328 413 448
ai_oep_cluster 86
ai_oep_tactics 31
ai_oep_search 356
ai_oep_rollout 61 74 431 646 830
ai_execution 394 580
movement_action 108
attack_action 278
trade 49
card_action 143
country_turn 70 130 258 310
unit_turn 161""".splitlines():
        tag,*lines=row.split()
        key='rules/'+tag+'.cpp'
        values=gc['files'][key]
        source=a/'src'/key
        assert sha(source)==values['hash']
        text=source.read_text('utf8').splitlines()
        markers[key]=values['hash']
        for line in map(int,lines):
            hits=[t for pos,_,_,_,t in values['functions'] if pos==line]
            assert hits and not any(k==key and n==line for k,n,_ in cross['missing']),(tag,line)
            chain[tag+':'+str(line)]=[sum(hits),text[line-1].strip()]
    for key,v in usage.items():
        assert 'line'not in v or not any(k==key and n==v['line']for k,n,_ in cross['missing'])
    stats={}
    for tag,line in [('theater_joint_intel',965),('theater_forward_state',49),('theater_forward_model',773),
                     ('theater_forward_state',74),('theater_forward_state',93)]:
        key='rules/'+tag+'.cpp'
        stats[tag+':'+str(line)]=dict(gc['files'][key]['lines'])[line]
    probes=Counter(tag for tag in ['witness.exe','cost0.exe','cost1.exe']if (base/tag).exists())
    assert len(probes)==3
    build=json.loads((base/'count/compile_commands.json').read_text('utf8'))
    units=[v['command'] for v in build if '/src/rules/' in v['file'].replace('\\','/')]
    assert units and all('-DEW4_1805_CANDIDATE=1' in cmd and '--coverage' in cmd and '-O0' in cmd for cmd in units)
    return dict(source='95316a926157aea046f08f4ac83f1c296c2fd30a',
                library=usage,compiled=len(units),objects=len(gc['notes']),paired=out,inputs=sha(base/'inputs'),
                chain=chain,markers=markers,usage=stats,records=dict(items),bytes=len(full),
                builds={tag:sha(base/tag)for tag in probes},raw=sha(base/'gcov.json'),check=cross,
                panels=panels,conditional=check_panels(panels))


if __name__=='__main__':
    data=measured(Path(sys.argv[1]).resolve())
    with (here/'inventory265.json').open('x',encoding='utf8',newline='\n') as f:
        json.dump(data,f,ensure_ascii=False,sort_keys=True,indent=1)
        f.write('\n')
    print(data['conditional'],data['usage'])
