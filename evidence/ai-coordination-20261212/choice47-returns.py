"""Join #91 terminal positions with the following #92 handovers by country and unit."""
import csv
import sys
from collections import Counter, defaultdict
from pathlib import Path

base = Path(__file__).resolve().parent


def table(name):
    with (base / name).open(encoding='utf8') as f:
        return list(csv.DictReader(f, delimiter='\t'))


def returns():
    prior = [r for r in table('diversity45-actions.tsv') if r['arm'] == 'after']
    current = table('choice47-actions.tsv')
    active = {(r['round'], int(r['tick']) + 1): r for r in table('choice47-decisions.tsv')
              if r['mode'] == '0' and r['tick_mode'] == '3' and r['physical'] != r['distinct']}
    preceding = defaultdict(list)
    following = defaultdict(list)
    for r in prior:
        preceding[int(r['round'])].append(r)
    for r in current:
        following[int(r['round'])].append(r)
    joined = []
    for t in sorted(following):
        earlier, later = preceding[t - 1], following[t]
        actors = {}
        for window in (earlier, later):
            moved = [r for r in window if r['command'] == '1']
            assert len(moved) == len({(r['seat'], r['unit']) for r in moved})
        for r in earlier:
            if r['command'] == '1':
                actors[r['seat'], r['unit']] = r
        for b in later:
            if b['command'] != '1':
                continue
            a = actors.get((b['seat'], b['unit']))
            if not a:
                continue
            assert a['dst'] == b['src']
            if b['dst'] != a['src']:
                joined.append(None)
                continue
            key = b['unit']
            lo, hi = int(a['tick']), int(b['tick'])
            same = all(a[k] == b[k] for k in ('mission', 'target'))
            all_hits = [r for r in earlier + later if r['command'] in ('3', '10')
                        and key in (r['unit'], r['opp_id'])]
            between = [r for r in earlier if int(r['tick']) > lo] + [r for r in later if int(r['tick']) < hi]
            hits = [r for r in between if r['command'] in ('3', '10') and key in (r['unit'], r['opp_id'])]
            # A move into the old tile documents a visit, not the other unit's intention.
            visits = [r for r in between if r['command'] == '1' and r['dst'] == a['src'] and r['unit'] != key]
            same_country = sum(r['seat'] == b['seat'] for r in visits)
            hp = int(b['src_hp']) - int(a['src_hp'])
            same_distance = all(r['before'] == r['after'] and int(r['before']) >= 0 for r in (a, b))
            tag = active.get((b['round'], hi))
            if tag:
                assert (tag['unit'], tag['seat']) == (key, b['seat'])
            joined.append(dict(round=str(t), seat=b['seat'], unit=key, prior_tick=str(lo), tick=str(hi),
                               start=a['src'], via=b['src'], prior_target=a['target'], target=b['target'],
                               prior_mission=a['mission'], mission=b['mission'], same_order=int(same),
                               equal_distance=int(same_distance), hp_change=hp, two_turn_attacks=len(all_hits),
                               attacks_between=len(hits), visits=len(visits), own_visits=same_country,
                               claims_first=a['claims'], claims_back=b['claims'], guard=b['guard'],
                               oep=b['oep'], redundant_decision=tag['seq'] if tag else '-'))
    return len(joined), [r for r in joined if r]


if __name__ == '__main__':
    total, rows = returns()
    print('moves on both turns', total, 'returned', len(rows))
    for k in ('same_order', 'hp_change', 'two_turn_attacks', 'attacks_between', 'visits', 'own_visits'):
        print(k, Counter(r[k] for r in rows).most_common(8))
    if len(sys.argv) == 2:
        with Path(sys.argv[1]).open('x', encoding='utf8', newline='') as stream:
            wr = csv.DictWriter(stream, rows[0].keys(), delimiter='\t', lineterminator='\n')
            wr.writeheader()
            wr.writerows(rows)
    else:
        assert table('choice47-returns.tsv') == [{k: str(x) for k, x in r.items()} for r in rows]
