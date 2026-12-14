"""Check the published aggregates and paired identities without starting a game."""
from collections import Counter
from pathlib import Path
import csv
import hashlib
import json
import re

root = Path(__file__).resolve().parent


def load(name):
    with (root / ('directive44-' + name + '.tsv')).open(encoding='utf-8', newline='') as f:
        rows = list(csv.DictReader(f, delimiter='\t'))
    assert rows and all(None not in r and None not in r.values() for r in rows)
    for row in rows:
        for key, value in row.items():
            if key.endswith(('_sha256', '_hash')):
                assert re.fullmatch('[0-9a-f]{64}', value)
    return rows


def part(rows, **tags):
    return [r for r in rows if all(r[k] == v for k, v in tags.items())]


def total(rows, names):
    return tuple(sum(int(r[n]) for r in rows) for n in names.split())


def count(rows, **tags):
    return len(part(rows, **tags))


def strikes(rows):
    return [r for r in rows if r['command'] in ('3', '10')]


def vectors(text):
    return [tuple(map(int, item.split(','))) for item in text.split('|')]


def run_seats():
    seats, steps = load('seats'), load('steps')
    assert len(seats) == 106 and len(steps) == 2557
    assert all(r['accepted'] == '1' for r in steps)
    with (root / 'return43-pairs.tsv').open(encoding='utf8') as f:
        old = {r['game'][:5] + '-' + r['country']: r
               for r in csv.DictReader(f, delimiter='\t')}
    assert len(old) == 45
    assert set(old) == {r['sample'] for r in seats} == {r['sample'] for r in steps}
    for case, past in old.items():
        group = part(seats, sample=case)
        split, = {r['split'] for r in group}
        arms = ['before', 'final'] if split == 'reserved' else ['before', 'slate', 'endpoints', 'final']
        assert [r['arm'] for r in group] == arms
        assert {r['source_sha256'] for r in group} == {past['original_save_sha256']}
        attacks = []
        for row in group:
            assert max(int(row['n1']), int(row['n2'])) <= 96
            assert total([row], 'rng rejections') == (0, 0)
            assert int(row['nodes']) == int(row['n1']) + int(row['n2'])
            if row['arm'] == 'before':
                for field in 'moves rev attack wait toward away own opp other'.split():
                    assert row[field] == past['after_' + field]
            if row['arm'] not in ('before', 'final'):
                continue
            rs = part(steps, sample=case, arm=row['arm'])
            hits = strikes(rs)
            attacks.append([tuple(r[k] for k in 'phase unit command from to own_loss enemy_loss'.split())
                            for r in hits])
            moves = part(rs, command='1')
            edges = {(r['unit'], r['phase']): r for r in moves}
            assert len(edges) == len(moves)
            back = [r for (u, p), r in edges.items() if p == '1' and (u, '2') in edges
                    and r['from'] == edges[u, '2']['to'] and r['to'] == edges[u, '2']['from']]
            near = sum(int(r['before']) > int(r['after']) >= 0 for r in moves)
            away = sum(0 <= int(r['before']) < int(r['after']) for r in moves)
            equal = sum(int(r['before']) == int(r['after']) >= 0 for r in moves)
            assert len(moves) == near + away + equal
            assert total([row], 'toward equal away rev moves attack other own opp') == (
                near, equal, away, len(back), len(moves), len(hits), len(rs)-len(moves)-len(hits),
                *total(hits, 'own_loss enemy_loss'))
            names = 'open_sea_markers other_changes cities ports'
            assert total(rs, names) == total([row], names)
        assert attacks[0] == attacks[1]
    assert len({r['source_sha256'] for r in seats}) == 23
    for arm, expected in [('before', (999, 482, 311, 206, 83, 84, 490, 1082, 6587, 5972)),
                          ('final', (1197, 510, 480, 207, 85, 84, 490, 1082, 6590, 5972))]:
        rs = part(seats, arm=arm)
        assert total(rs, 'moves toward equal away rev attack own opp nodes wait') == expected
    assert count(seats, arm='final', split='reserved') == 37
    assert count(seats, arm='final', split='reserved', same='1') == 12
    assert count(seats, arm='final', same='1') == 16
    for label, expected in zip(['before', 'slate', 'endpoints', 'final'], [208, 214, 248, 249]):
        rs = part(seats, arm=label, split='inspect')
        assert len(rs) == 8
        assert total(rs, 'moves rev attack own opp') == (expected, 13, 25, 143, 317)


def run_offers():
    offers = load('offers')
    assert Counter(r['observed'] for r in offers) == {
        'scored': 6, 'equal': 22, 'partial': 14, 'unresolved': 71}
    assert len({(r['sample'], r['unit']) for r in part(offers, observed='scored')}) == 4
    for r in offers:
        opts = vectors(r['options'])
        best = max(opts, key=lambda t: t[2])
        assert best[1] == int(r['rank1']) and best[4] == 1 and best[3] > int(r['before'])
        okay = max((t for t in opts if not t[4]), key=lambda t: t[2])
        assert okay[1] == int(r['admitted'])
        if r['observed'] == 'scored':
            assert okay[1] != int(r['source'])
        elif r['alternates'] == '-':
            assert r['observed'] == 'unresolved'
        else:
            assert all(t[4] < t[1] for t in vectors(r['alternates']))
            assert any(t[4] == t[2] for t in vectors(r['alternates'])) == (r['observed'] == 'equal')
    routes = load('routes')
    assert len(routes) == 161
    assert len({(r['sample'], r['phase'], r['unit'], r['source']) for r in routes
                if r['winner'] == r['compatible']}) == 31
    tactical = load('tactical')
    assert len(tactical) == 10
    for r in tactical:
        scores = vectors(r['positive_moves'])
        assert max(scores, key=lambda t: t[1])[2]
        assert max(t[1] for t in scores if not t[2]) == int(r['score'])
    assert [r['unit'] for r in tactical if int(r['score']) > int(r['best_other'])] == ['4103', '4103']
    first, second = part(tactical, unit='4103')
    assert first['final'].startswith('1,17420,17852,1|') and second['final'] == '0,17852,17852,-1'


def run_windows():
    summary, events = load('windows'), load('events')
    assert len(summary) == 12 and len(events) == 3545
    assert all(r['accepted'] == '1' for r in events)
    for rnd in ['16', '31', '66', '116']:
        all_rows = part(summary, round=rnd)
        assert len({r['source_sha256'] for r in all_rows}) == 1
        assert len({r['first_rng'] for r in all_rows}) == 1
        if rnd in ('16', '66'):
            a, b = part(all_rows, config='off')
            assert a['arm'] != b['arm'] and all(a[t] == b[t] for t in a if t != 'arm')
        a, b = part(all_rows, config='on')
        for r in [a, b]:
            rs = part(events, round=rnd, arm=r['arm'])
            ids = [int(t['tick']) for t in rs]
            assert ids == sorted(set(ids))
            assert r['end'] == 'round_boundary' and r['next_seat'] == '0'
            assert int(r['next_round']) == int(rnd) + 1
            assert r['refusals'] == '0' and int(r['peak']) <= 96
            shifts = part(rs, command='1')
            assert all(int(t['unit']) and t['src'] != t['dst'] for t in shifts)
            hits = strikes(rs)
            assert all(t['seat'] != t['opp_country'] and int(t['opp_hp']) >= int(t['other_loss'])
                       and int(t['src_hp']) >= int(t['self_loss']) for t in hits)
            directions = {(t['seat'], t['opp_country']) for t in hits}
            both = {(i, j) for i, j in directions if i < j and (j, i) in directions}
            assert total([r], 'submitted move attack mutual own enemy splash') == (
                len(rs), len(shifts), len(hits), len(both), *total(hits, 'self_loss other_loss splash'))
            assert total([r], 'claims cities ports') == total(rs, 'claims cities ports')
            assert int(r['closer']) == sum(int(t['before']) > int(t['after']) >= 0 for t in shifts)
            assert int(r['away']) == sum(0 <= int(t['before']) < int(t['after']) for t in shifts)
        for stream in ['battle', 'strategy', 'platform']:
            length = stream + '_changes'
            prefix = stream + '_prefix'
            digest = stream + '_sha256'
            assert a[prefix] == b[prefix]
            assert int(a[prefix]) <= min(int(a[length]), int(b[length]))
            assert (a[prefix] == a[length] == b[length]) == (a[digest] == b[digest])
            if rnd == '116':
                assert a[digest] == b[digest]
    assert total(part(summary, config='off', arm='final'), 'steps submitted') == (3262, 860)
    for arm, expected in [('before', (1678, 1182, 197, 28, 7, 1, 1502, 3071)),
                          ('final', (1867, 1377, 192, 26, 7, 1, 1443, 3035))]:
        rs = part(summary, config='on', arm=arm)
        assert total(rs, 'submitted move attack mutual cities ports own enemy') == expected
    r116 = part(events, round='116')
    fields = 'seat unit src dst opp_country opp_id command self_loss other_loss splash'.split()
    old, new = [[tuple(t[n] for n in fields) for t in strikes(part(r116, arm=arm))]
                for arm in ['before', 'final']]
    assert old == new and len(new) == 50
    choices = load('choices')
    assert len(choices) == 7 and count(choices, outcome='oep_explicit_wait') == 2
    for t in choices:
        assert t['old_sha256'] == t['new_sha256']
        assert t['trial_available'] == t['trial_attack'] == '1'
        assert (int(t['trial_land']), int(t['trial_target']), 0, 0) in vectors(t['portfolio'])
        if t['outcome'] == 'oep_explicit_wait':
            assert t['active'] == '0' and t['src'] == t['step']
        else:
            assert int(t['active']) > 0
            rnd, version, tick = t['cut'].split('-')
            arm = {'old': 'before', 'new': 'final'}[version]
            move, = part(events, round=rnd[1:], arm=arm, tick=str(int(tick) + 1))
            assert (move['unit'], move['src'], move['dst'], move['command'], move['plan_kind']) == (
                    t['unit'], t['src'], t['step'], '1', t['kind'])


def run_search():
    rows, totals = load('search'), load('diversity')
    assert len(rows) == 517 and len(totals) == 49
    for c in load('choices'):
        fragment = part(rows, cut=c['cut'])
        groups = part(totals, cut=c['cut'])
        best, = part(fragment, stage='best')
        assert best['total'] == c['total'] and best['ply1'] == c['ply1']
        trial = tuple(int(c[x]) for x in ['src', 'trial_land', 'trial_target'])
        assert [int(r['sequence']) for r in fragment] == list(range(1, len(fragment) + 1))
        for group in groups:
            records = part(fragment, stage=group['stage'])
            order, effective = set(), set()
            for t in records:
                assert t['reuse'] == '0' and t['surge_slot'] == '-1'
                moves = vectors(t['actions'])
                assert len({m[0] for m in moves}) == len(moves) == int(c['friendlies'])
                order.add(tuple((m[0], m[3], m[4]) for m in moves))
                effective.add(tuple((m[0], m[3], m[4]) for m in moves if m[5] == 0))
                assert int(t['matches']) == int(any(m[:3] == trial for m in moves))
            assert total([group], 'entries full active matched') == (
                len(records), len(order), len(effective), sum(int(t['matches']) for t in records))
        final, = part(groups, stage='final')
        assert int(final['active']) < int(final['full']) == int(final['entries'])
    rs = part(totals, cut='r66-new-1963')
    assert total(part(rs, stage='pool'), 'entries active') == (12, 6)
    assert total(part(rs, stage='final'), 'entries active') == (4, 1)
    assert total(part(rs, stage='draw'), 'entries matched') == (52, 0)


def run_client():
    meta = json.loads((root / 'directive44-build.json').read_text(encoding='utf-8'))
    assert meta['head'] == '3e45c89b87a460daed729b2c4b8d1e9899411d3a'
    assert meta['config'] == {'enhanced_GU': '11', 'comparison_nodes': 96, 'save_version': 29}
    assert meta['android']['signed_apk_on_device'] == meta['sha256']['1805-Android.apk']
    assert meta['android']['loaded_arm64'] == meta['android']['libraries']['lib/arm64-v8a/libew4_android.so']
    assert not meta['physical_phone_verified'] and not meta['long_run_includes_this_revision']
    assert meta['requires_owner_acceptance']
    for name in ['checks', 'activation']:
        assert hashlib.sha256((root / f'directive44-{name}.tsv').read_bytes()).hexdigest() == meta[name + '_sha256']
    checks = load('checks')
    assert Counter(c['round'] for c in checks) == {'2': 4, '3': 3}
    for c in checks:
        assert c['version'] == 'v=29' and c['decoded_round'] == 'R=' + c['round']
        assert c['seat'] == 'seat=2'
        assert all(c[k].endswith('=1') for k in 'game_state position turn battle_rng platform_rng strategy_rng'.split())
    events = load('activation')
    assert all(r['mask'] == '3' for r in events)
    assert Counter(r['mode'] for r in events) == meta['paired_modes'] == {'normal': 43, 'fast': 43}


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Checks require Python without -O')
    run_seats()
    run_offers()
    run_windows()
    run_search()
    run_client()
    print('OK: 45 seats, 113 filtered choices, 4 paired handovers, 2 OFF controls, 7 OEP cuts, 7 V29 checks')
