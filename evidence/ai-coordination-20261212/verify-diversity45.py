"""Check public #91 comparisons without loading a save or playing a turn."""
import csv
import json
from collections import Counter, defaultdict
from pathlib import Path


root = Path(__file__).resolve().parent


def read(name):
    with (root / ('diversity45-' + name + '.tsv')).open(encoding='utf-8', newline='') as f:
        return list(csv.DictReader(f, delimiter='\t'))


def count(rows, key):
    return sum(int(r[key]) for r in rows)


def group(rows, *keys):
    groups = defaultdict(list)
    for row in rows:
        groups[tuple(row[k] for k in keys)].append(row)
    return groups


def pair(a, b):
    for key in ('round', 'seq', 'tick', 'seat', 'anchor', 'friend', 'enemy', 'seed', 'surge',
                'mid', 'mid_unique', 'pop', 'pooled', 'eligible'):
        assert a[key] == b[key], (key, a, b)
    assert a['surge'] == '0'
    assert all(b[k] == '1' for k in ('kept_pool', 'kept_final', 'kept_deep'))
    assert int(b['distinct']) >= int(a['distinct'])
    assert int(b['union']) >= int(a['union'])
    assert int(b['rank']) >= int(a['rank'])
    assert b['physical'] == b['distinct']
    assert int(b['ply1']) + int(b['replay']) <= int(a['ply1']) + int(a['replay'])
    if b['policy'] != 'early':
        for k in ('ply2', 'ply3', 'physical'):
            assert int(b[k]) <= int(a[k]), (k, a, b)
    if b['policy'] == 'memo':
        assert b['same'] == '1' and a['rank'] == b['rank'] and a['winner'] == b['winner']
    if b['policy'] == 'after':
        assert b['finals'] == b['effective']
    for r in (a, b):
        assert int(r['physical']) == int(r['replay']) + 1
        assert max(int(r['ply2']), int(r['ply3'])) <= int(r['physical'])
        assert int(r['union']) <= int(r['finals']) + int(r['protect'])
        if r['same'] == '1':
            assert all(r[k] == a[k] for k in ('first', 'step', 'dst', 'kind'))


def compare(rows, name, modes, expected):
    subset = [r for r in rows if r['group'] == name]
    grouped = group(subset, 'cut') if 'cut' in subset[0] else group(subset, 'round', 'seq')
    for k, decisions in grouped.items():
        assert [r['policy'] for r in decisions] == modes, k
        for b in decisions[1:]:
            pair(decisions[0], b)
    a = [d[0] for d in grouped.values()]
    b = [d[-1] for d in grouped.values()]
    metrics = (
        len(a), count(a, 'distinct'), count(b, 'distinct'), count(a, 'physical'), count(b, 'physical'),
        count(a, 'ply1') + count(a, 'replay'), count(b, 'ply1') + count(b, 'replay'),
        count(a, 'union'), count(b, 'union'), len(b) - count(b, 'same'),
        sum(int(y['rank']) > int(x['rank']) for x, y in zip(a, b)),
        sum(int(y['physical']) > int(x['physical']) for x, y in zip(a, b)),
    )
    assert metrics == expected, (name, metrics)
    return grouped


def check_refill(groups, expected):
    # Use the original ordinary prefix. The post-compaction prefix may include
    # a protected representative, so only the final union is comparable.
    totals = Counter()
    for a, b in groups.values():
        duplicates = int(a['finals']) - int(a['effective'])
        possible = min(duplicates, int(a['eligible']))
        gained = int(b['union']) - int(a['union'])
        assert b['kept_final'] == b['kept_pool'] == '1'
        assert 0 <= possible == gained, (a['round'], a['tick'], possible, gained)
        # Some last-generation keys may already have received an earlier reply.
        # pooled - distinct is a conservative lower bound on those that did not.
        outside = max(0, int(b['pooled']) - int(b['distinct']))
        unspent = int(a['physical']) - int(b['physical'])
        assert unspent >= 0
        totals.update(
            slots=int(a['finals']), effective=int(a['effective']), duplicates=duplicates,
            replaceable=possible, replaced=gained, no_alternative=duplicates - possible,
            decisions_with_replacements=int(possible > 0),
            remaining_cases=int(outside > 0 and unspent > 0),
            remaining_floor=min(outside, unspent),
        )
    keys = ('slots', 'effective', 'duplicates', 'replaceable', 'replaced', 'no_alternative',
            'decisions_with_replacements', 'remaining_cases', 'remaining_floor')
    assert tuple(totals[k] for k in keys) == expected, totals


def check_samples():
    decisions = read('decisions')
    cuts = read('cuts')
    assert len(decisions) == 5642 and len(cuts) == 76
    dx = compare(decisions, 'diagnose', ['before', 'memo', 'refill', 'early'],
                 (801, 2749, 3803, 5025, 3803, 43855, 20361, 1871, 2645, 14, 18, 12))
    reserved = compare(decisions, 'reserved', ['before', 'after'],
                       (1219, 3600, 5806, 7531, 5806, 67101, 30589, 2411, 3990, 23, 25, 0))
    assert sum(int(b['distinct']) > int(a['distinct']) for a, b in reserved.values()) == 924
    assert sum(a['rank'] == b['rank'] and b['same'] == '0' for a, b in reserved.values()) == 1
    assert sum(b['kept_draws'] == '0' for a, b in reserved.values()) == 18
    assert sum(b['kind'] == '-1' for a, b in reserved.values()) == 7
    selected = compare(cuts, 'selected', ['before', 'after'],
                       (31, 86, 165, 193, 165, 1784, 829, 55, 119, 14, 18, 0))
    focus = compare(cuts, 'focal', ['before', 'after'],
                    (7, 27, 42, 51, 42, 412, 207, 17, 27, 3, 3, 0))
    check_refill(focus, (26, 13, 13, 10, 10, 3, 5, 0, 0))
    check_refill(selected, (123, 48, 75, 64, 64, 11, 30, 3, 3))
    check_refill(reserved, (4793, 2237, 2556, 1579, 1579, 977, 825, 47, 49))
    print('OK all 10 + 64 + 1579 fillable ordinary slots, with the original pools fixed')
    targets = set()
    for key, (a, memo, refill, early) in dx.items():
        if (int(early['physical']) > int(a['physical']) or early['kept_draws'] == '0' or
                any(r['same'] == '0' or int(r['rank']) > int(a['rank']) for r in (refill, early))):
            targets.add(key)
    assert targets == {(a['round'], a['seq']) for a, b in selected.values()}
    for a, b in selected.values():
        ref = dx[a['round'], a['seq']][0]
        assert all(a[x] == ref[x] for x in set(a) & set(ref) - {'group'})
        assert a['sha256'] == b['sha256']
    with (root / 'directive44-choices.tsv').open(encoding='utf-8') as f:
        known = {r['cut']: r for r in csv.DictReader(f, delimiter='\t')}
    assert len(known) == len(focus)
    for (cut,), (a, b) in focus.items():
        assert known[cut]['source_sha256'] == a['sha256'] == b['sha256']
        assert known[cut]['src'] == a['first']
        for k in ('unit', 'anchor', 'front', 'step', 'dst', 'total', 'kind'):
            assert known[cut][k] == a[k]
    assert sum(int(a['effective']) for a, b in focus.values()) == 13
    assert sum(int(a['finals']) for a, b in focus.values()) == 26
    assert sum(int(b['union']) for a, b in focus.values()) == 27
    for name, totals in [('memo', (2749, 2749, 19307, 0)), ('refill', (3486, 3486, 20044, 12))]:
        sample = [r for r in decisions if r['policy'] == name]
        assert (count(sample, 'physical'), count(sample, 'distinct'),
                count(sample, 'ply1') + count(sample, 'replay'),
                len(sample) - count(sample, 'same')) == totals
    strict = selected['r61-1716',]
    assert [int(strict[i][x]) for (i, x) in [(0, 'rank'), (1, 'strict_rank'), (1, 'rank')]] == [65, 65, 102]
    print('OK 801 diagnostic decisions, 31 targeted cuts, 7 earlier cuts, 1219 held-out decisions')


def check_rounds():
    rounds = read('rounds')
    first = read('first')
    off = read('off')
    actions = read('actions')
    assert len(actions) == 9426
    per_arm = group(actions, 'round', 'arm')
    assert len(rounds) == len(per_arm) == 22 and len(first) == 11
    assert [int(t['round']) for t in off] == [16, 66]
    assert count(off, 'submitted') == 860 and count(off, 'refusals') == 0
    summaries = {}
    fights = {}
    for t in rounds:
        key = t['round'], t['arm']
        assert key not in summaries
        summaries[key] = t
        rows = per_arm[key]
        assert int(t['peak']) <= 96 and t['planner_rng_changes'] == '0'
        assert len(rows) == int(t['submitted']) and t['refusals'] == '0'
        assert all(r['accepted'] == '1' for r in rows)
        ticks = [int(r['tick']) for r in rows]
        assert ticks == sorted(set(ticks)) and ticks[-1] <= int(t['steps'])
        moves = [r for r in rows if r['command'] == '1']
        assert all(r['uid_match'] == '1' for r in moves)
        assert all(min(int(r['before']), int(r['after'])) >= 0 for r in moves)
        assert len(moves) == int(t['move'])
        assert sum(int(r['before']) > int(r['after']) for r in moves) == int(t['closer'])
        assert sum(int(r['before']) < int(r['after']) for r in moves) == int(t['away'])
        assert sum(r['before'] == r['after'] for r in moves) == int(t['equal'])
        hits = [r for r in rows if r['command'] in ('3', '10')]
        assert len(hits) == int(t['attack']) <= int(t['battle_changes'])
        assert all(int(r['unit']) and int(r['opp_id']) and r['seat'] != r['opp_country'] for r in hits)
        assert sum(int(r['opp_hp']) > 0 and r['opp_hp'] == r['other_loss'] for r in hits) == int(t['defeats'])
        directions = {(int(r['seat']), int(r['opp_country'])) for r in hits}
        mutual = {tuple(sorted((a, b))) for a, b in directions if (b, a) in directions}
        assert len(mutual) == int(t['mutual'])
        assert len({r['unit'] for r in hits} & {r['opp_id'] for r in hits}) == int(t['units'])
        fights[key] = hits, mutual
        for col, raw in [('own', 'self_loss'), ('enemy', 'other_loss'), ('splash', 'splash'),
                         ('cities', 'cities'), ('ports', 'ports'), ('claims', 'claims')]:
            assert int(t[col]) == count(rows, raw)
    for t in first:
        r = t['round']
        a, b = (summaries[r, u] for u in ('before', 'after'))
        for k in ('group', 'source_sha256', 'rng_initial', 'strategy_path', 'strategy_changes'):
            assert a[k] == b[k]
        if r == '86':
            assert a['end_sha256'] == b['end_sha256'] and a['raw_tsv'] == b['raw_tsv']
            assert t['first_change'] == t['first_rng'] == '-'
        else:
            assert int(t['first_change']) < int(t['first_rng'])
            assert a['end_sha256'] != b['end_sha256'] and t['before'] != t['after']
        (left, x), (right, y) = (fights[r, u] for u in ('before', 'after'))
        columns = 'seat unit src opp_country opp_id dst command'.split()
        for name in ('common_hits', 'same_damage'):
            l, h = (Counter(tuple(i[k] for k in columns) for i in rows) for rows in (left, right))
            assert sum((l & h).values()) == int(t[name])
            columns.extend(['self_loss', 'other_loss', 'splash'])
        for delta, label in ((x - y, 'lost_mutual'), (y - x, 'added_mutual')):
            assert ('|'.join(f'{a}-{b}' for a, b in sorted(delta)) or '-') == t[label]
    keys = 'review nodes submitted move closer away attack own enemy defeats mutual units cities ports'.split()
    for arm, expected in [
        ('before', [335, 26994, 4689, 3630, 2120, 392, 378, 2713, 5703, 65, 41, 85, 13, 1]),
        ('after', [335, 26977, 4737, 3667, 2123, 415, 403, 3000, 5984, 58, 44, 96, 11, 0]),
    ]:
        items = [r for r in rounds if r['arm'] == arm]
        assert [count(items, key) for key in keys] == expected
    print('OK 11 handover pairs, 9426 settled commands, 781 attacks, 2 disabled controls')


def check_entry():
    pairs = group(read('cuts'), 'cut', 'policy')
    plans = read('production')
    assert len(pairs) == len(plans) == 76
    for row in plans:
        current, = pairs.pop((row['cut'], row['policy']))
        assert all(row[k] == current[k] for k in row if k != 'input_stem')
    diffs = 0
    for before, after in group(plans, 'cut').values():
        assert before['policy'] == 'before' and after['policy'] == 'after'
        diffs += any(before[k] != after[k] for k in ('first', 'step', 'dst', 'kind'))
    assert diffs == 17
    tests = read('tests')
    assert len(tests) == len({x['test'] for x in tests}) == 40
    assert all(float(row[key]) >= 0 for key in ('ON_pass_seconds', 'OFF_pass_seconds') for row in tests)
    assert {'oep-tactics', 'operator_gu_oep_timing', 'zero_heap_in_operator_rollout'} <= {
        x['test'] for x in tests}
    print('OK 38 one-step production comparisons and 40 paired regression rows')


def check_exchanges():
    import runpy
    summarize = runpy.run_path(str(root / 'diversity45-exchanges.py'))['matchups']
    codes = {int(t['seat']): t['code'] for t in read('countries')}
    assert len(set(codes.values())) == len(codes) == 32
    actual = summarize(read('actions'), codes)
    assert actual == read('exchanges')
    for (arm,), rows in group(actual, 'arm').items():
        refs = [t for t in read('rounds') if t['arm'] == arm]
        assert count(rows, 'attacks_l') + count(rows, 'attacks_r') == count(refs, 'attack')
        assert count(rows, 'losses_l') + count(rows, 'losses_r') == count(refs, 'own') + count(refs, 'enemy')
        assert all(int(t['later_to_attacker']) == int(t['direct_reverse']) + int(t['ally_to_attacker'])
                   for t in rows)
        for subset, expected in (
            (rows, {'before': (41, 36, 86, 28, 15, 64), 'after': (44, 39, 98, 33, 15, 75)}),
            ([t for t in rows if t['round'] in ('36', '86', '101', '106')],
             {'before': (10, 10, 30, 12, 7, 20), 'after': (11, 10, 36, 14, 7, 25)}),
        ):
            assert (count(subset, 'mutual'), sum(int(t['linked_later']) > 0 for t in subset),
                    count(subset, 'linked_later'), count(subset, 'later_from_victim'),
                    count(subset, 'direct_reverse'), count(subset, 'ally_to_attacker')) == expected[arm]
    print('OK 193 country pair observations, including the four reserved windows')


def check_positive():
    with (root / 'seed39.tsv').open(encoding='utf-8') as f:
        seeds = {(r['round'], r['friendly']): r['seed'] for r in csv.DictReader(f, delimiter='\t')}
    entries = read('seeds')
    assert len(entries) == 128
    a, b = entries[::2], entries[1::2]
    assert len(seeds) == 64
    for left, right in zip(a, b):
        assert left['policy'] == 'before' and right['policy'] == 'after'
        assert left['seed'] == seeds.pop((left['round'], left['actors']))
        assert left['fields'] == left['seeds'] == '1'
        for key in 'round actors seed fields seeds rank total src step dst kind'.split():
            assert left[key] == right[key]
        for key in 'ply1 replay ply2 ply3'.split():
            assert int(left[key]) >= int(right[key])
    assert [count(x, 'ply1') + count(x, 'replay') for x in (a, b)] == [3914, 2240]
    assert [count(x, 'replay') + len(x) for x in (a, b)] == [492, 454]
    samples, sweeps = (group(read(k), 'build', 'group') for k in ('timings', 'sweeps'))
    assert samples.keys() == sweeps.keys() == {('ON', 'control'), ('ON', 'enhanced'), ('OFF', 'control')}
    for k, data in samples.items():
        pivotal = [t for t in data if int(t['ran'])]
        assert len(data) == 270 and len(pivotal) == 54
        assert count(data, 'seed') == count(data, 'field') == 27
        values = [sorted(float(t['ms']) for t in v)[len(v) * 95 // 100] for v in (data, pivotal)]
        ratios = sorted(float(t['ratio']) for t in sweeps[k])
        assert len(ratios) == 7 and ratios[3] >= 2 and max(values) < 1
        if k[1] == 'enhanced':
            assert values == [0.0509, 0.0736] and ratios[3] == 3.922817
    print('OK 64 seeded pairs, 810 timing samples, 21 paired sweeps')


def check_clients():
    import hashlib
    build = json.loads((root / 'diversity45-build.json').read_text(encoding='utf-8'))
    for kind in ('saves', 'activation', 'checks'):
        # The delivered Windows tables use CRLF. Reconstruct those bytes on an LF checkout.
        data = (root / ('diversity45-' + kind + '.tsv')).read_bytes().replace(b'\r\n', b'\n')
        assert hashlib.sha256(data.replace(b'\n', b'\r\n')).hexdigest() == build[kind + '_sha256']
    assert build['head'] == 'dd3380a7055c2541d5c63b6307712f80169334cf'
    assert build['config'] == dict(enhanced_GU='11', comparison_nodes=96, save_version=29)
    assert not build['physical_phone_verified'] and not build['long_run_includes_this_revision']
    assert build['requires_owner_acceptance']
    assert build['android']['signed_apk_on_device'] == build['sha256']['1805-Android.apk']
    assert build['android']['loaded_arm64'] == build['android']['libraries']['lib/arm64-v8a/libew4_android.so']
    assert build['windows']['executable'] == build['sha256']['1805-Windows/TheaterDesk.exe']
    logs = read('activation')
    assert len(logs) == len(group(logs, 'mode', 'seat', 'event')) == 90
    assert all(int(e['sequence']) == i and e['mask'] == '3' for i, e in enumerate(logs, 1))
    assert Counter(e['mode'] for e in logs) == build['paired_modes'] == dict(normal=44, fast=46)
    assert Counter(e['event'] for e in logs) == dict(g_field=26, u_considered=64)
    for k in ('normal', 'fast'):
        assert {int(e['seat']) for e in logs if e['mode'] == k and e['event'] == 'u_considered'} == set(range(32))
    saves = read('saves')
    assert len(saves) == 11 and all(t['version'] == '29' for t in saves)
    digests = {x['source']: x['sha256'] for x in saves}
    checks = read('checks')
    assert len(checks) == 7 and sum(c['prompt'] == 'prompt=1' for c in checks) == 3
    for row in checks:
        assert row['version'] == 'v=29' and row['seat'] == 'seat=2'
        assert row['decoded_round'] == 'R=' + row['round']
        assert row['peer_generation'] == row['decoded_generation']
        assert row['raw_equal'] == ('before_match=1' if row['prompt'] == 'prompt=0' else 'before_match=0')
        for key in 'game_state position turn battle_rng platform_rng strategy_rng'.split():
            assert row[key].endswith('=1')
    groups = group(read('route'), 'client', 'phase')
    summary = read('route-summary')
    assert len(groups) == len(summary) == 4
    assert summary[0]['arm_start'] == summary[1]['arm_start']
    assert summary[2]['arm_start'] != summary[3]['arm_start']
    assert count(summary, 'submitted') == 853
    for s in summary:
        rows = groups[s['client'], s['phase']]
        assert len(rows) == int(s['submitted']) and s['refusals'] == '0'
        assert all(int(x['order_tick']) + 1 == int(x['tick']) and x['accepted'] == '1' for x in rows)
        assert int(s['peak']) <= 96 and s['after_prompt_and_rng_match'] == '1'
        assert sum(r['command'] in ('3', '10') for r in rows) == int(s['attack'])
        if s['client'] == 'dd3380a':
            label = 'r1relocated' if s['phase'] == '1' else 'r2attack'
            assert digests['arm/' + label + '.ew4save'] == s['arm_start']
            assert digests[f"arm/r{int(s['phase'])+1}ready.ew4save"] == s['arm_end']
    local = { (x['phase'], x['tick']): x for phase in '12' for x in groups['dd3380a', phase] }
    for phase, tick, unit, tile, target, damage, loss in [
        (1, 479, 5, 6799, 7015, 24, 25), (2, 559, 2, 6582, 7015, 66, 24), (2, 566, 11, 7229, 7230, 44, 31)
    ]:
        r = local[str(phase), str(tick)]
        assert [int(r[k]) for k in ('seat', 'unit', 'src', 'dst', 'other_loss', 'self_loss')] == [
            0, unit, tile, target, damage, loss]
        assert r['opp_country'] == '2' and r['command'] == '3'
    for phase, tick in [('1', '477'), ('2', '557')]:
        assert local[phase, tick]['pending'] == '3'
        assert local[phase, str(int(tick)+2)]['previous'] == '3'
    assert local['2', '555']['pending'] == local['2', '566']['previous'] == '-1'
    print('OK 90 activation events, 11 save fingerprints, 7 state comparisons, 853 route commands')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Run without -O to enable the checks')
    check_samples()
    check_rounds()
    check_entry()
    check_exchanges()
    check_positive()
    check_clients()
