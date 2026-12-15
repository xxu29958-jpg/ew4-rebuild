"""Reconcile public 96-node visit projections with authoritative command digests."""
import csv
import hashlib
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SHA = {
    'scores': '3fe0fdd6f51d4383eb4421f743759278520dbab9da1a46d3d0dada0a52a27864',
    'details': 'c85640c8616b240ab83d8eb41bd75084270876d919d9798c8b70da7439d3fab5',
    'repeated': '0e6c349368f9c1b148888f11e57c3ce9cce91d71a7b7bd22b4efcfea65066f04',
    'ends': 'a5f1381b9e65319913035731d5b7e6623a998f4b1440fd341b9d58fe80137132',
    'actions': '6190948694cc33e1d76e1a472863259a4f6b3663937baeff0a884d9824dc00be',
    'austria-ends': '518c0a6f7cb5f66cde5a74bd0e214c4c87fe97377be8f2b145453ac77162c633',
    'austria': '73a1634b921d1b4789b8b98fc8391a920e61ebdcb6c029e95c53e932725a9153',
}


def table(label):
    path = ROOT / ('narrow136-' + label + '.tsv')
    data = path.read_bytes().replace(b'\r\n', b'\n')
    if hashlib.sha256(data).hexdigest() != SHA[label]:
        raise ValueError(path.name)
    return list(csv.DictReader(data.decode().splitlines(), delimiter='\t'))


def numbers(row, names):
    return tuple(int(row[k]) for k in names.split())


def verify():
    arms, winners, info = {}, {}, {}
    for r in table('scores'):
        name = r['position']
        mask, side, picked, total = numbers(r, 'mask side picked total')
        key = name, mask, side
        assert key not in arms and mask.bit_count() == 7 and side in (10, 11)
        assert info.setdefault(name, r['seen']) == r['seen']
        cols = [list(map(int, r[k].split(','))) for k in ('ids', 'paid', 'visits', 'depth', 'score')]
        expected = [i + (i >= 8) for i in range(12) if (mask >> i) & 1]
        if side == 11:
            expected.append(8)
        assert cols[0] == sorted(expected) and sum(cols[1]) == total <= 96
        assert min(cols[1]) >= 1 and min(cols[2]) >= 0
        roots = {i: (p, v, d, s) for i, p, v, d, s in zip(*cols, strict=True)}
        assert roots[picked][1] and roots[picked][-1] == max(t[-1] for t in roots.values() if t[1])
        arms[key], winners[key] = roots, picked

    losses, flips, visits = set(), set(), defaultdict(list)
    pairs = {(n, m) for n, m, _ in arms}
    assert len(pairs) == 132 and len(arms) == 264 and len(info) == 11
    for k in pairs:
        a, b = (arms[k + (s,)] for s in (10, 11))
        for i in a:
            assert not a[i][1] or b[i][1]
            if a[i][2] == 4 and b[i][2] < 4:
                losses.add(k + (i,))
        if winners[k + (11,)] not in (8, winners[k + (10,)]):
            flips.add(k)
    affected = {k[:2] for k in losses}
    assert (len(losses), len(affected), len(flips), len(affected & flips)) == (31, 23, 12, 2)
    assert sum(v == 8 for v in winners.values()) == 24

    for r in table('details') + table('repeated'):
        m, s, i, j = numbers(r, 'mask side root index')
        k = r['position'], m, s
        assert list(arms[k])[j] == i
        spent, cap, value, ok, base = numbers(r, 'cost cap value valid base')
        p, c, f = numbers(r, 'p2 p3 p4')
        assert 1 + p + c + f == spent <= cap <= 96 and min(p, c, f) >= 0
        replies, options, follow, cut = numbers(r, 'n2 n3 n4 cut2')
        assert ok == (not (cut and replies == 0))
        assert not follow or options
        v2, v3, v4 = numbers(r, 'v2 v3 v4')
        adjustment = -(max(0, v3 - v4) // 2) if follow else 0
        expected = min(base, v3) + adjustment if options else min(base, v2) if replies else base
        assert value == expected
        visits[k + (i,)].append(r)
    for key, group in visits.items():
        paid, count, depth, _ = arms[key[:3]][key[3]]
        assert 1 + sum(int(r['cost']) for r in group) == paid
        valid = [r for r in group if r['valid'] == '1']
        assert len(valid) == count
        assert max((4 if int(r['n4']) else 3 if int(r['n3']) else 2 if int(r['n2']) else 1
                    for r in valid), default=1) == depth
    for k in flips:
        for side in (10, 11):
            assert k + (side, winners[k + (10,)]) in visits or k in affected
            assert k + (side, winners[k + (11,)]) in visits
    tally = Counter()
    for n, m, i in losses:
        [x], [y] = (visits[n, m, s, i] for s in (10, 11))
        assert numbers(x, 'draw base') == numbers(y, 'draw base')
        assert y['cost'] == y['cap'] and int(x['cost']) > int(y['cost'])
        tally['raise'] += int(y['value']) > int(x['value'])
        tally['cut'] += int(y['cut2'])
        tally['changed'] += x['k2'] != y['k2']
    assert tally == {'raise': 28, 'cut': 24, 'changed': 15}
    uk, at = 'gbr-4225648176-01_r16_s16036', 'aus-2735807809-01_r8_s5682'
    [x], [y] = (visits[uk, 2111, side, 4] for side in (10, 11))
    assert numbers(x, 'v3 v4 value') == (1345, 1315, 1330)
    assert numbers(y, 'v3 n4 value') == (1364, 0, 1364)
    assert x['k2'].endswith('_46_5057') and y['k2'].endswith('_88_18519')
    for side, last in ((10, 793), (11, 814)):
        v = visits[at, 3103, side, 4]
        assert [(int(r['draw']), int(r['value'])) for r in v] == [(0, 785), (7, last)]

    for position, label, actions, seat, ticks, orders, saves in (
        (uk, 'ends', 'actions', 1, 1536, 491, 3), (at, 'austria-ends', 'austria', 2, 1039, 353, 2)
    ):
        results, events = table(label), table(actions)
        own = [r for r in events if int(r['seat']) == seat]
        sent = [r for r in own if r['command'] == '3']
        taken = [r for r in events if int(r['opp_country']) == seat and r['command'] == '3']
        for r in results:
            key = position, int(r.get('mask', 3103)), int(r['side'])
            i = winners[key]
            assert numbers(r, 'root score') == (i, arms[key][i][-1])
            assert numbers(r, 'ticks accepted own') == (ticks, orders, len(own))
            assert numbers(r, 'attacks received') == (len(sent), len(taken))
            loss = sum(int(t['self_loss']) for t in sent) + sum(int(t['other_loss']) for t in taken)
            other = sum(int(t['other_loss']) for t in sent) + sum(int(t['self_loss']) for t in taken)
            assert numbers(r, 'own_loss opponent_loss') == (loss, other)
            assert numbers(r, 'claims cities') == tuple(sum(int(t[k]) for t in own) for k in ('claims', 'cities'))
            if seat == 1:
                assert numbers(r, 'next_ticks next_orders') == (115, 38)
                assert numbers(r, 'cash industry food') == tuple(
                    sum(int(t[k + '0']) - int(t[k + '1']) for t in own) for k in ('money', 'industry', 'food'))
        assert len({t['commands_sha'] for t in results}) == len({t['rng_sha'] for t in results}) == 1
        assert len({t['end_sha'] for t in results}) == saves
        if seat == 1:
            assert len({t['next_log_sha'] for t in results}) == 1
            assert len({t['next_end_sha'] for t in results}) == saves
            at_city = [numbers(t, 'tick unit command other_loss') for t in events if t['dst'] == '5057']
            assert at_city == [(8, 202, 3, 14), (20, 513, 1, 0), (348, 46, 3, 46), (352, 212, 3, 12)]
    print('132 matched pools, 31 reduced horizons, 15 changed replies, 3 paired handovers')


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Checks require assertions')
    verify()
