"""Project already charged complete panels without running a search or reading hidden scenarios."""
from pathlib import Path
from fractions import Fraction as F
import hashlib
import json
import sys
if not __debug__:raise RuntimeError("enable assertions")

args=sys.argv
report=Path(args[1])
repo=report.parents[1]
relay,fair,output=map(Path,args[19:22])
sys.argv=args[:19]
sys.path[:0]=[str(report),str(repo/"tools"),str(repo/"examples/dispatch")]
from scope186 import current
from paths178 import plans
from projection167 import projections
from against153 import setup
from strategy_lab.continuation import Estimate,WorldSet
from panels154 import dispatch
from strategy_lab.batches import integer_risk
from strategy_lab.continuation import Objective

def original():
    prior=json.loads((report/"admission185.json").read_bytes())['rows']
    for j,(k,x)in enumerate(current.items()):
        common,_,pool,_=setup(x,plans[k])
        assert x.brief[1][:16]==prior[j][0]
        if not common:continue
        rows,groups,proof=[],{},projections(x,plans[k])
        for i in sorted(pool):
            obj,plan=plans[k][i]
            c=x.candidates[i]
            assert int(c[8])==3
            n=int(c[21])
            series=[(int(e[3]),int(e[8]))for e in x.events if e[:2]==["E","4"]and int(e[2])==i and e[9]=="1"][:n]
            assert [d for d,y in series]==list(range(n))
            worlds=WorldSet((k,x.brief[1]),(x.summary[1],x.brief[6]),(4,x.summary[3],x.brief[4]),tuple(range(n)))
            estimate=Estimate.evaluate(worlds,obj,series,recorded=pool[i])
            group=groups.setdefault(proof[i],len(groups))
            rows.append([i,group,str(obj.weight),obj.adjustment,pool[i],estimate.values])
        yield [j,int(x.summary[2]),int(x.summary[6]),rows]

def delivery():
    for j,winner,estimates,_,paid in dispatch(relay):
        if not estimates:continue
        rows=[[i,jj,str(x.objective.weight),x.objective.adjustment,x.score,x.values]
              for jj,(i,x)in enumerate(estimates.items())]
        yield [j,paid,winner,rows]

def stall():
    assert hashlib.sha256(fair.read_bytes()).hexdigest()=="81a578116e659bcf3ecd4f8427e80f89dca2bf7842464da541116978e80f1d60"
    code=fair.read_text(encoding="utf8")
    data=json.loads(code.split('<script id="data" type="application/json">')[1].split('</script>')[0])
    for name,item in data.items():
        for cases in item["cases"]:
            for case in cases:
                # One authorized policy for each offer, using its bulletin.
                # These are plans, not values of independent row optima.
                rows=[]
                for i,offer in enumerate(case["offers"]):
                    plan=offer["choices"][1]
                    series=tuple(v*24 for v in plan["net"])
                    assert Objective(F(1,4)).apply(*integer_risk(series))[1]==plan["score"]
                    rows.append([i,i,"1/4",0,plan["score"],series])
                if len(rows)<2:continue
                key=(name,case["wages"],case["cash"])
                yield [key,case["used"],max(rows,key=lambda r:r[4])[0],rows]

if __name__=="__main__":
    data={}
    for name,it in [("original",original()),("dispatch",delivery()),("fair",stall())]:
        data[name]=list(it)
        print(name,len(data[name]),sum(t[1]for t in data[name]),sum(len(t[3])for t in data[name]))
    with output.open("x",encoding="ascii",newline="\n")as f:
        print(json.dumps(data,separators=(",",":")),file=f)
