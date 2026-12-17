"""Bind the sealed evidence and reduce the actual opportunities without disclosing roots."""
from collections import Counter
from pathlib import Path
from copy import deepcopy
import hashlib,json,sys
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from logged268 import assemble,charged,sha
from edge268 import run as edge


def serial(d):return json.dumps(d,sort_keys=True,ensure_ascii=True,separators=(',',':'))


def collapse(u):
    return dict(events=dict(sum((Counter(row)for row in u['direct'].values()),Counter())),
                opponents=len(u['direct']),totals=u['stock'],steps=u['steps'],commands=u['commands'],
                cost=u['time'])


def release(p):
    def public(z):
        return {k:z[k]for k in ('price','new','occupied','commands','paid','sensitivity')}
    return dict(first=p['divergence'][0],offers=list(map(public,p['auxiliary'])),
                normal=collapse(p['normal']),quiet=collapse(p['quiet']),
                same_counterpart=sum(int(s==t)for s,t in p['other'].values()),
                fought=len(p['other']))


def reconstruct(x):
    pre=json.loads((x/'preopen.json').read_bytes())
    assert sha(x/'preopen.json')=='64ec66a5b36b48dede5e6b9b54eed326982c7931ce171ea2fbbd30c10d9c6a6b'
    for file in ('ablate268.py','check268.py','logged268.py','make268.py','vertices268.py','watch268.hpp'):
        assert sha(here/file)==pre[file]
    for file in ('tools/strategy_lab/reports.py','tests/portable_reports.py'):
        assert sha(here.parents[1]/file)==pre[Path(file).name]
    for exe in ('read.exe','mute.exe'):
        assert sha(x/'readback'/exe)==pre[exe]
    data=dict(inputs=sha(x/'preopen.json'),commitment=pre['split.txt'],edge=edge())
    for name in ('boxes','vertices'):
        f=x/(name+'.json')
        data[name]=dict(result=json.loads(f.read_bytes()),cost=charged(f))
    trials=assemble(x)
    data['ledger']=hashlib.sha256(serial(trials).encode()).hexdigest()
    for key,v in trials.items():
        rows=v['paths']
        data[key]=v|dict(paths=list(map(release,rows)),seeds=len({p['seed']for p in rows}))
    data['seed_overlap']=len({p['seed']for p in trials['pilot']['paths']}&{p['seed']for p in trials['hold']['paths']})
    return data


def budget(cost):
    assert cost['code']==0 and cost['ns']>0 and cost['peak']>0
    assert len(cost['sha'])==len(cost['err'])==64


def verify(d):
    assert d['edge']==edge()and d['commitment']=='1f117f029735b7cb327338b6c5574f0bdb3a59462c6bb217181f73b757986edd'
    assert len(d['ledger'])==64 and not d['seed_overlap']
    for key in ('boxes','vertices'):
        body=d[key]
        budget(body['cost'])
        assert body['cost']['stderr']==0
        portable=serial(body['result'])
        # The console may have used CRLF on Windows.
        assert body['cost']['sha'] in [hashlib.sha256((portable+ending).encode()).hexdigest()
                                      for ending in ('\r\n','\n')]
    vertex=d['vertices']['result']['total']
    assert vertex['cases']==vertex['dp_boxes']==5120
    assert 0<vertex['one_point']<=vertex['exact_envelope']<=5120
    assert vertex['probes']==6
    for name,count in [('small',4096),('delivery',1024),('large',512)]:
        z=d['boxes']['result'][name]['total']
        assert z['cases']==count and 0<=z['charged']<=z['max_charged']*count<=96*count
        assert z['completions']>=count and z['old_rows']>=count and z['new_rows']>=count
        assert z['oracle_scores']>=2*z['completions']
        assert z['strict_revealed']+z['null_ideal']<=z['nested']<=count
        for tag in ('menuQ','singleQ','menuI','singleI'):
            for suffix,cap in (('.corner',1),('.restricted',3)):
                b=tag+suffix+'.'
                assert z.get(b+'sharp',0)+z.get(b+'bounded',0)==count
                assert count<=z[b+'boxes']<=cap*count
                assert z[b+'cells']<=count*(180000 if cap==3 and tag.endswith('Q')else 0)
            if name!='large':
                assert z[tag+'.full.sharp']==count
                assert z[tag+'.full.cells']==0
                assert count<=z[tag+'.full.boxes']<=count+2*z['completions']
        if name=='large':
            assert z['completions']==8*count
            continue
        assert z['singleQ.dp.sharp']==z['singleQ.dp.boxes']==z['singleQ.restricted.sharp']==count
        assert z['singleQ.dp.cells']<=180000*count
        if name=='delivery':
            assert z['nested']==count and not z['sign_reversal']and z['strict_revealed']<=z['eligible']
    for field,key in [('charged','charged'),('dp_cells','singleQ.dp.cells')]:
        assert vertex[field]==sum(d['boxes']['result'][k]['total'][key]for k in ('small','delivery'))
    for name,n,groups,roots in (('pilot',45,30,38),('hold',96,96,82)):
        y=d[name]
        assert len(y['costs'])==len(y['aggregate'])==2
        for t in y['costs']:budget(t)
        normal,quiet=y['aggregate']
        for u in [normal,quiet]:
            assert u['starts']==n and u['roots']==roots==u['tree']+u['shared']
            assert u['paid']<=96*roots and u['steps']>=u['commands']>0
            assert u['nominees']>=u['finalists']>=u['roots']>=u['positive']>=u['capped']
            assert u['raw']>=u['post_cap']>=u['positive']
            assert u['post_cap']<=18*u['positive']
            assert u['strict']<=u['unequal']<=roots
            assert u['positive_orders']==u['advance']+u['only_reserves']
            assert u['max_quote']>=u['empty_proxy']
            assert u['positive_orders']>=u['without_hostile']>=u['without_new']
            assert u['opportunity_cells']>=u['opportunity_occupied']
            assert u['without_new']<=u['without_belief']
            assert u['positive']>=u['no_contact']>=u['no_new']
            assert u['menu_calls']>=u['belief_calls']
        for k in ('nominees','finalists','paid','trials','positive_orders','raw','post_cap',
                  'strict','strict_margin','unequal','tree','shared','visible_target'):
            assert normal[k]==quiet[k]
        assert y['observed']['groups']==groups and 0<y['seeds']<=len(y['paths'])
        assert len(y['paths'])==min(4 if name=='hold'else 2,y['observed']['shift'])
        for row in y['paths']:
            a,b=row['offers']
            assert (a['price'],a['paid'],a['sensitivity'])==(b['price'],b['paid'],b['sensitivity'])
            assert a['price']<=18 and a['paid']<=96
            assert 0<row['first']<=min(a['commands'],b['commands'])
            assert row['normal']['totals'][0]==row['quiet']['totals'][0]
            for tag in ('normal','quiet'):
                v=row[tag]
                assert v['steps']>=v['commands']>0
                assert len(v['totals'])==5 and all(len(q)==9 for q in v['totals'])
                assert v['opponents']<=row['fought'] and row['same_counterpart']<=row['fought']
                budget(v['cost'])


def tamper(d):
    edits=['boxes.result.large.total.max_charged','vertices.result.total.dp_cells',
           'boxes.result.small.total.menuQ/full/sharp','vertices.cost.peak',
           'hold.observed.groups','hold.aggregate.0.trials','pilot.aggregate.1.paid',
           'hold.paths.0.quiet.totals.0.3','hold.paths.1.offers.0.price',
           'pilot.paths.1.first','hold.paths.0.normal.steps','seed_overlap']
    for path in edits:
        v=deepcopy(d)
        *seq,key=path.split('.')
        body=v
        for k in seq:body=body[int(k)if k.isdigit()else k]
        key=int(key) if key.isdigit() else key.replace('/','.')
        body[key]=0 if body[key]else 1000000
        try:verify(v)
        except AssertionError:continue
        raise AssertionError(path)
    return len(edits)


if __name__=='__main__':
    body=json.loads((here/'reports268.json').read_bytes())
    verify(body)
    if len(sys.argv)==2:assert serial(body)==serial(reconstruct(Path(sys.argv[1])))
    else:assert len(sys.argv)==1
    print('verified boxes, extremes, spent work, delivery, two observation arms and continuation; rejected',tamper(body))
