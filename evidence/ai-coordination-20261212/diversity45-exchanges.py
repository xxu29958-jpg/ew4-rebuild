"""Summarize active attacks and direct links by country pair within a handover."""
import csv
import sys
from collections import defaultdict
from pathlib import Path

columns = ('round arm left right left_code right_code attacks_l attacks_r losses_l losses_r '
           'first last mutual both_as_target later_from_victim later_to_attacker '
           'direct_reverse ally_to_attacker linked_later first_link earlier_tick').split()


def matchups(actions, codes):
    pairs = defaultdict(list)
    for row in actions:
        if row['command'] in ('3', '10') and row['accepted'] == '1':
            shot = {k: int(row[k]) for k in (
                'tick', 'seat', 'unit', 'opp_country', 'opp_id', 'self_loss', 'other_loss')}
            a, b = sorted((shot['seat'], shot['opp_country']))
            pairs[int(row['round']), row['arm'], a, b].append(shot)
    results = []
    for (r, arm, a, b), rows in pairs.items():
        assert a != b
        by_side = [sum(row['seat'] == c for row in rows) for c in (a, b)]
        costs = [sum(row['self_loss'] if row['seat'] == c else row['other_loss'] for row in rows)
                 for c in (a, b)]
        active = {x['unit'] for x in rows}
        attacked = {x['opp_id'] for x in rows}
        victim = attacker = direct = other = links = 0
        first_link = prior_tick = '-'
        for i, shot in enumerate(rows):
            # Each later command counts at most once per column. A direct response
            # requires both reversed identities in the very same earlier attack.
            earlier = [x for x in rows[:i] if x['seat'] == shot['opp_country']]
            on_self = [x for x in earlier if x['opp_id'] == shot['unit']]
            on_attacker = [x for x in earlier if x['unit'] == shot['opp_id']]
            rev = [x for x in on_self if x['unit'] == shot['opp_id']]
            victim += bool(on_self)
            attacker += bool(on_attacker)
            direct += bool(rev)
            other += bool(on_attacker and not rev)
            if on_self or on_attacker:
                links += 1
                if first_link == '-':
                    first_link = shot['tick']
                    prior_tick = (rev or on_attacker or on_self)[-1]['tick']
        results.append([r, arm, a, b, codes[a], codes[b], *by_side, *costs,
                        rows[0]['tick'], rows[-1]['tick'], int(all(by_side)), len(active & attacked),
                        victim, attacker, direct, other, links, first_link, prior_tick])
    return [dict(zip(columns, map(str, x))) for x in results]


if __name__ == '__main__':
    root = Path(__file__).resolve().parent
    with (root / 'diversity45-countries.tsv').open(encoding='utf8') as f:
        codes = {int(t['seat']): t['code'] for t in csv.DictReader(f, delimiter='\t')}
    with (root / 'diversity45-actions.tsv').open(encoding='utf8') as f:
        data = matchups(csv.DictReader(f, delimiter='\t'), codes)
    with (root / 'diversity45-exchanges.tsv').open(encoding='utf8') as f:
        if data != list(csv.DictReader(f, delimiter='\t')):
            raise ValueError('Mismatch in the directional exchange summary')
    for arm in ('before', 'after'):
        rows = [x for x in data if x['arm'] == arm]
        print(arm, {k: sum(int(x[k]) for x in rows) for k in columns[12:19]})
