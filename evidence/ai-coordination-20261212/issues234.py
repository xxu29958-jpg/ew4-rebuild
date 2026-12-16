"""Observe prior assignments, review, receipts and limited outcomes in archived traces.

Arguments are the earlier paired and long-play directories respectively.
No source snapshots, individual seeds, player data or credential paths in
the output. The original groups are historical observations, not holdout.
"""
import csv
from collections import Counter, defaultdict
import json
from pathlib import Path
from statistics import median
import sys


def table(base, name):
    with (base / (name+".tsv")).open(encoding="utf8") as f:
        yield from csv.DictReader(f,delimiter="\t")


def cohorts(folder):
    detail = defaultdict(Counter)
    summaries = defaultdict(lambda: defaultdict(list))
    assert len([f for f in folder.iterdir() if (f/"final.ew4save").is_file()]) == 78
    for path in sorted(folder.iterdir()):
        if not (path/"final.ew4save").is_file():
            continue
        config, = table(path,"experiment")
        seat = int(config["seat"])
        name = "advised" if not seat else "autonomous"
        stat = detail[name]
        stat["sessions"] += 1
        first = [k for k in table(path,"diplomacy-events") if int(k["round"]) <= 20
                 and k["reason"] == "exhaustion_truce" and "0" in (k["actor_a"],k["actor_b"])]
        stat["truce"] += bool(first)
        metrics = {int(k["round"]):k for k in table(path,"theater-metrics") if k["seat"]=="0"}
        stats = {int(k["round"]):k for k in table(path,"rounds") if k["seat"]=="0"}
        assert all(int(k["focal_seat"])==seat and k["country"]=="fra" for k in stats.values())
        assert 21 in metrics
        summaries[name]["wars21"].append(int(metrics[21]["active_wars"]))
        if 61 in stats:
            stat["at61"] += 1
            for col in ("cities","units"):
                summaries[name][col+"61"].append(int(stats[61][col]))
    return {k: dict(v) | {kk:median(vv) for kk,vv in summaries[k].items()} for k,v in detail.items()}


def receipts(game, records):
    config, = table(game, "experiment")
    focal = int(config["seat"])
    p = game/"probe"
    stat = Counter()
    step = {}
    national = defaultdict(dict)
    pressure = defaultdict(set)
    for d in table(p, "reviews"):
        rd,seat,at,sector = (int(d[k]) for k in ("round","seat","step","sector"))
        if seat:  # Focus on the same country in each authority condition.
            continue
        assert step.setdefault(rd,at) == at
        if int(d["observed_enemies"]) > 0 and int(d["enemy_threat"]) > 0:
            pressure[rd].add(sector)
        target = int(d["chosen_target"])
        mission = int(d["chosen_mission"])
        for name in filter(None,d["reserves"].split(",")):
            uid = int(name)
            assert uid > 0 and target >= 0 and mission >= 0 and uid not in national[rd]
            national[rd][uid] = sector,mission,target
    roles = {}
    waits = set()
    for row in table(p,"opportunities"):
        if row["seat"] != "0" or row["committed"] != "1":
            continue
        k = int(row["step"]),int(row["ordinal"])
        who = int(row["lead_unit_id"])
        rd = int(row["round"])
        assert k not in roles
        roles[k] = (rd,who,int(row["target_tile"]),int(row["lead_reserve_bound"]),
                    row["order_source"],int(row["sector"]))
        if row["disposition"] == "ai_wait_applied" and k[0] >= step.get(rd,10**12):
            waits.add((rd,who))
    acted = defaultdict(list)
    attacked = defaultdict(list)
    for a,s in zip(table(p,"actions"),table(p,"settlements"),strict=True):
        assert (a["step"],a["command_id"]) == (s["step"],s["command_id"])
        if int(s["applied"]) != 1:
            stat["rejected"] += 1
            continue
        rd,seat,t,who,src,to,victim = (int(a[k]) for k in
            ("round","seat","step","actor_unit_id","from_tile","to_tile","target_unit_id"))
        if seat:
            if victim and a["kind"] in ("attack","steady_attack"):
                attacked[victim].append((t,seat,who,src,to,-int(s["hp_delta"]),-int(s["attacker_hp_delta"])))
            continue
        if t < step.get(rd,10**12):
            stat["outside"] += 1
            continue
        role = roles.get((int(a["plan_step"]),int(a["ordinal"])))
        move = a["kind"] == "move"
        assert move or a["kind"] in ("attack","steady_attack")
        acted[rd,who].append((t,move,src,to,role,int(s["tile_captured"]),victim))
    stat["reviews"] = len(step)
    stat["multi"] = sum(len(pressure[rd])>=3 for rd in step)
    for rd in sorted(step):
        assignments = national[rd]
        previous = national.get(rd-1,{})
        if rd-1 in step:
            stat["omitted"] += len(previous.keys()-assignments.keys())
        multiple = len(pressure[rd])>=3
        stat.update(assignments=len(assignments), active_sectors=len({d[0] for d in assignments.values()}))
        if multiple:
            stat.update(multi_assigned=bool(assignments), multi_sectors=len({d[0] for d in assignments.values()}))
        for who,role in assignments.items():
            prior = previous.get(who)
            changed = prior is not None and prior != role
            sent = acted.get((rd,who),[])
            moves = [a for a in sent if a[1]]
            exact = [a for a in moves if a[3] == role[2]]
            selected = [a for a in sent if a[4] and a[4][0:2] == (rd,who)]
            bound = [a for a in selected if a[4][3] and a[4][2]==role[2] and a[4][5]==role[0]]
            stat.update(carried=bool(prior),retained=prior==role,changed=changed,
                        command=bool(sent), linked=bool(selected), matched=bool(bound),
                        wait_only=not sent and (rd,who) in waits,
                        unseen=not sent and (rd,who) not in waits, arrived=bool(exact), moves=bool(moves))
            separate = [a for a in selected if a[4][4]=="national_front" and a[4][2]==role[2]
                        and a[4][5]==role[0] and not a[4][3]]
            stat.update(aligned_front=bool(separate and not bound))
            for a in sent:
                if not a[4] or a[4][:2] != (rd,who):
                    stat["unmatched_order"] += 1
                elif a[4][3] and (a[4][2]!=role[2] or a[4][5]!=role[0]):
                    stat["foreign_binding"] += 1
            if not prior:
                continue
            cross = prior[0] != role[0]
            former = [a for a in acted.get((rd-1,who),[]) if a[1]]
            reversal = bool(former and moves and former[-1][2:4] == moves[0][3:1:-1])
            returned = rd>=3 and changed and national.get(rd-2,{}).get(who)==role
            contacts = [e for e in attacked[who] if step[rd-1] < e[0] < step[rd]]
            if changed:
                stat.update(reissued=bool(sent), new_bound=bool(bound), new_arrived=bool(exact), new_moved=bool(moves),
                            different_sector=cross, returned=returned, reversed=reversal,
                            previous_move=bool(former), previously_hit=bool(contacts))
                if cross:
                    stat.update(cross_goal=prior[2]!=role[2],cross_moved=bool(moves),cross_order=bool(sent),
                                cross_arrival=bool(exact),cross_hit=bool(contacts),cross_matched=bool(bound),
                                cross_reversed=reversal,cross_previous=bool(former))
                if returned or reversal or cross:
                    records.append(dict(rd=rd,who=who,prior=prior,current=role,
                               prior_move=[a[:4] for a in former],actions=[a[:4] for a in sent],
                               contacts=contacts,returned=returned,reversed=reversal,matched=bool(bound)))
            else:
                stat.update(held_reversed=reversal,held_moved=bool(moves),held_arrived=bool(exact))
    assert stat["assignments"] == stat["command"]+stat["wait_only"]+stat["unseen"]
    assert stat["carried"] == stat["retained"]+stat["changed"]
    return focal,stat


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    base, long_run = map(Path,sys.argv[1:3])
    plan = json.loads((base/"plan.json").read_bytes())
    result = {"archive":plan["head"],"cohorts":cohorts(long_run),"games":[]}
    groups = {}
    for path in sorted((base/"new").iterdir()):
        if not (path/"probe/reviews.tsv").is_file():
            continue
        cases = []
        player,stats = receipts(path,cases)
        config, = table(path,"experiment")
        group = groups.setdefault(config["seed"],len(groups))
        result["games"].append(dict(focal=player,group=group,stats=dict(stats)))
        # Optional private evidence; never used to fit a parameter or a rule.
        if len(sys.argv)>3:
            dest = Path(sys.argv[3]) / f"{player}-{group}.json"
            dest.open("x",encoding="utf8").write(json.dumps(cases))
    assert len(result["games"])==8
    print(json.dumps(result,indent=2))
