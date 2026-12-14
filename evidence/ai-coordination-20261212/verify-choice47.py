"""Verify published #92 data offline. No game, client, or original save required."""
import csv
import hashlib
import json
import math
import runpy
from collections import Counter, defaultdict
from pathlib import Path
from statistics import median

root = Path(__file__).resolve().parent


def load(name, prefix='choice47'):
    return (root / f'{prefix}-{name}.tsv').read_text(encoding='utf8')


def rows(name, prefix='choice47'):
    return list(csv.DictReader(load(name, prefix).splitlines(), delimiter='\t'))


def digest(s):
    return hashlib.sha256(s.encode('utf8')).hexdigest()


def totals(data, fields):
    return tuple(sum(int(row[k]) for row in data) for k in fields.split())


def group(data, *fields):
    by = defaultdict(list)
    for r in data:
        by[tuple(r[k] for k in fields)].append(r)
    return by


def as_int(row, fields):
    return tuple(int(row[k]) for k in fields.split())


def first(a):
    return int(a['ply1']) + int(a['replay'])


def decision_tables():
    combined = {}
    expected = {
        # count, repeated, old actual / unique, new, first-layer cost, finalist union, higher rank, changes
        'standard': (216, 111, 1611, 1475, 1549, 7979, 7253, 1203, 1246, 2, 2),
        'adjacent': (96, 53, 677, 608, 641, 3053, 2614, 490, 510, 0, 0),
        'boundaries': (3072, 1006, 24326, 22744, 23267, 102773, 94983, 13206, 13658, 29, 24),
        'focus': (884, 12, 4362, 4349, 4353, 23229, 23119, 3009, 3013, 0, 0),
        'reserved': (2505, 36, 12140, 12097, 12109, 65215, 64873, 8305, 8314, 0, 0),
    }
    for (label,), items in group(rows('trials') + rows('decisions'), 'stage').items():
        world = label in ('focus', 'reserved')
        keys = ('round', 'seq') if world else ('seq',)
        samples = list(group(items, *keys).values())
        guard_only = []
        for a, b in samples:
            assert (a['mode'], b['mode']) == ('0', '1')
            for k in ('seq', 'seat', 'anchor', 'friends', 'enemies', 'seed', 'surge', 'mid',
                      'mid_unique', 'pop', 'pooled', 'eligible', 'with_followup'):
                assert a[k] == b[k]
            assert all(b[k] == '1' for k in ('kept_pool', 'kept_deep', 'kept_final'))
            assert a['surge'] == '0'
            assert first(b) <= first(a)
            assert int(b['physical']) <= int(a['physical'])
            assert int(a['distinct']) <= int(b['distinct']) == int(b['physical'])
            assert int(b['rank']) >= int(a['rank'])
            for r in (a, b):
                assert int(r['physical']) == 1 + int(r['replay']) <= 33
                assert max(as_int(r, 'ply2 ply3')) <= int(r['physical'])
                assert int(r['union']) <= int(r['finals']) + int(r['protect'])
            assert int(b['union']) == int(b['finals']) + int(b['protect'])
            # Post-compaction guard and ordinary indices may shift. The FULL prior
            # set, including guards, bounds how many new finalists are possible.
            gained = int(b['union']) - int(a['union'])
            ceiling = min(int(a['eligible']), int(a['finals']) + int(a['protect']) - int(a['union']))
            ordinary = min(int(a['eligible']), int(a['finals']) - int(a['effective']))
            assert 0 <= ordinary <= gained <= ceiling
            if gained < ceiling:
                guard_only.append(int(a['seq']))
                assert gained == ordinary
                assert int(b['protect']) == int(a['protect']) - 1 and b['finals'] == a['finals']
                assert int(a['effective']) + int(a['safeguards']) == int(a['union']) + 1
            if b['same'] == '1':
                assert as_int(a, 'first step dst kind') == as_int(b, 'first step dst kind')
            if world:
                assert gained == ceiling
                assert int(b['ply2']) <= int(a['ply2']) and int(b['ply3']) <= int(a['ply3'])
                assert b['same'] == '1' and a['winner'] == b['winner'] and a['rank'] == b['rank']
                assert a['tick'] == b['tick'] and a['unit'] == b['unit']
            else:
                assert a['inputs'] == b['inputs']
                for r in (a, b):
                    combined[label, r['seq'], r['mode']] = r
        assert guard_only == {
            'standard': [135, 200], 'boundaries': [366, 371, 372, 378, 384, 750, 756, 762, 768]
        }.get(label, [])
        x, y = zip(*samples)
        stats = (len(x), sum(r['physical'] != r['distinct'] for r in x), *totals(x, 'physical distinct'),
                 *totals(y, 'physical'), sum(map(first, x)), sum(map(first, y)), *totals(x, 'union'),
                 *totals(y, 'union'), sum(int(b['rank']) > int(a['rank']) for a, b in samples),
                 sum(b['same'] == '0' for b in y))
        assert stats == expected.pop(label), (label, stats)
        print(label, stats)
    assert not expected
    v = rows('trials')
    assert [sum(int(b[k]) > int(a[k]) for a, b in zip(v[::2], v[1::2])) for k in ('ply2', 'ply3')] == [6, 34]
    assert [max(int(b[k]) - int(a[k]) for a, b in zip(v[::2], v[1::2])) for k in ('ply2', 'ply3')] == [2, 2]
    assert {a['seq'] for a, b in zip(v[::2], v[1::2]) if a['rank'] == b['rank'] and b['same'] == '0'} == {
        '652', '653', '658', '659'}
    return combined


def examples(samples):
    reject = rows('rejected')
    original = reject[::2]
    bad = reject[1::2]
    assert len(original) == len(bad) == 216
    assert sum(r['physical'] != r['distinct'] for r in original) == 55
    assert sum(first(a) < first(b) for a, b in zip(original, bad)) == 24
    assert [x['seq'] for x, y in zip(original, bad) if int(x['physical']) < int(y['physical'])] == ['117']
    assert (original[116]['physical'], bad[116]['physical'], samples['standard', '117', '1']['physical']) == (
        '7', '8', '7')
    for old in original:
        full = samples['standard', old['seq'], '0']
        assert all(full[k] == old[k] for k in ('seed', 'inputs', 'physical', 'ply1', 'rank', 'first', 'step', 'dst'))
    un = rows('unreachable')
    assert len(un) == 96 and totals(un, 'paid move_only also_same_target also_spent both') == (658, 658, 630, 649, 619)
    cuts = group(rows('detail'), 'stage', 'seq', 'mode')
    assert len(cuts) == 16
    for key, records in cuts.items():
        final = [r for r in records if r['role'] == 'final']
        best = max(final, key=lambda r: (int(r['rank']), int(r['first_score']), -int(r['signature'])))
        prior, selected = records[-2:]
        assert prior['role'] == 'earlier' and selected['role'] == 'selected'
        expected = prior if int(prior['rank']) > int(best['rank']) else best
        assert expected['signature'] == selected['signature'] == samples[key]['winner']
        assert selected['rank'] == samples[key]['rank']
        if key[0] == 'boundaries' and key[2] == '1':
            assert best['rank'] == prior['rank'] == '-36' and best['signature'] != prior['signature']
    tracks = group(rows('settle'), 'case', 'arm')
    assert len(tracks) == 6
    for (case, arm), data in tracks.items():
        start, end = data[0], data[-1]
        trial = samples['standard', case, str(int(arm == 'after'))]
        assert start['seed'] == trial['seed']
        assert as_int(start, 'first_rank first_source first_step first_target') == as_int(trial, 'rank first step dst')
        assert {x['kind'] for x in data} >= {'choice', 'first_attack'}
        assert end['terminal'] == '1'
    for a, b in zip(tracks['117', 'before'], tracks['117', 'after'], strict=True):
        assert all(a[k] == b[k] for k in a if k != 'arm')
    assert tracks['29', 'after'][-1]['units'] == '0.3@12=15,1.2@21=33'
    assert '0.4@22=80' in tracks['110', 'after'][-1]['units']
    assert rows('seeds') == [t for t in rows('seeds', 'diversity45') if t['policy'] == 'after']
    assert len(rows('seeds')) == 64 and all(r['fields'] == r['seeds'] == '1' for r in rows('seeds'))


def world():
    assert digest(load('pre')) == '5f5f92cbe4a060d005cfdf71d5b8fff0275e6b5e372014308117cf980a3c62e7'
    assert digest(load('inputs')) == 'a7af7212aaacce19815bfcae0d9011c4af69eb15707e976cba8d88c9affac1e3'
    old = {t['round']: t['end_sha256'] for t in rows('rounds', 'diversity45') if t['arm'] == 'after'}
    turns = rows('rounds')
    assert len(turns) == 11
    for pre, source, t in zip(rows('pre'), rows('inputs'), turns, strict=True):
        assert all(pre[k] == source[k] for k in pre)
        assert old[pre['prior_round']] == pre['prior_end_sha256']
        assert int(pre['round']) == int(pre['prior_round']) + 1
        assert t['round'] == source['round'] and t['stage'] == source['stage']
        assert t['submitted'] == t['settled'] and t['refusals'] == t['planning_rng_changes'] == '0'
        assert t['original_log'] == t['fixed_log'] and t['original_end'] == t['fixed_end']
        assert t['peak'] == '96'
    assert totals(turns, 'steps submitted reviews nodes oep battle strategy platform') == (
        19048, 4483, 335, 26937, 3389, 390, 129, 94)
    decisions = rows('decisions')[::2]
    assert len({x['seat'] for x in decisions}) == 29
    repaired = rows('decisions')[1::2]
    assert sum(int(a['distinct']) < int(b['distinct']) for a, b in zip(decisions, repaired)) == 15
    assert sum(int(a['finals']) + int(a['protect']) - int(a['union']) for a in decisions) == 32
    assert {(t['round'], t['seq']) for t in repaired if t['kept_draws'] == '0'} == {('27', '117'), ('67', '157')}
    assert sum(int(r['with_followup']) for r in decisions) == 573
    assert Counter(t['oep'] for t in decisions) == {
        'oep_explicit_wait': 1713, 'oep_accepted': 1674, 'oep_wait_fallback': 2}
    decision_count = Counter(x['round'] for x in decisions)
    actions = rows('actions')
    tally = Counter(x['round'] for x in actions)
    assert all(tally[t['round']] == int(t['submitted']) and decision_count[t['round']] == int(t['oep'])
               for t in turns)
    ordered = {(r['round'], int(r['tick'])): r for r in actions}
    assert len(ordered) == 4483
    assert all(r['accepted'] == '1' for r in actions)
    for r in decisions:
        if r['tick_mode'] != '3':
            assert r['tick_mode'] == '6'
            continue
        settled = ordered[r['round'], int(r['tick']) + 1]
        assert all(settled[k] == r[k] for k in ('unit', 'command', 'seat', 'via', 'oep', 'anchor', 'target'))
        if r['oep'] == 'oep_accepted':
            assert r['first'] == settled['src'] and r['step'] == settled['dst']
    moves = [r for r in actions if r['command'] == '1']
    assert len(moves) == 3461 and all(r['uid_match'] == '1' for r in moves)
    assert all(min(as_int(r, 'before after')) >= 0 for r in moves)
    assert sum(int(r['after']) < int(r['before']) for r in moves) == 2044
    assert sum(int(r['after']) > int(r['before']) for r in moves) == 435
    assert totals(actions, 'cities ports') == (15, 1)
    shots = [r for r in actions if r['command'] in ('3', '10')]
    assert len(shots) == 377 and totals(shots, 'self_loss other_loss') == (2578, 5531)
    codes = {int(t['seat']): t['code'] for t in rows('countries', 'diversity45')}
    exchanges = runpy.run_path(str(root / 'diversity45-exchanges.py'))['matchups'](actions, codes)
    assert exchanges == rows('exchanges')
    assert totals(exchanges, 'mutual linked_later direct_reverse ally_to_attacker') == (36, 79, 16, 56)
    assert sum(int(r['linked_later']) > 0 for r in exchanges) == 31
    reserve = {r['round'] for r in turns if r['stage'] == 'reserved'}
    linked = [r for r in exchanges if r['round'] in reserve]
    assert sum(x['round'] in reserve for x in actions) == 3178
    assert sum(x['round'] in reserve for x in shots) == 282
    assert totals(linked, 'mutual linked_later direct_reverse ally_to_attacker') == (24, 63, 13, 43)
    assert sum(int(r['linked_later']) > 0 for r in linked) == 21
    assert [ordered['62', k]['unit'] for k in (386, 388, 390)] == ['820'] * 3
    assert [ordered['62', k]['command'] for k in (386, 388, 390)] == ['3', '1', '3']
    assert ordered['17', 840]['unit'] == ordered['17', 1304]['opp_id'] == '85'
    assert ordered['17', 840]['opp_id'] == ordered['17', 1304]['unit'] == '730'
    total, back = runpy.run_path(str(root / 'choice47-returns.py'))['returns']()
    assert (total, len(back)) == (2876, 224)
    assert rows('returns') == [{k: str(v) for k, v in r.items()} for r in back]
    assert sum(x['round'] in reserve for x in back) == 173
    assert sum(x['same_order'] for x in back) == 171
    assert sum(x['attacks_between'] > 0 for x in back) == 20
    assert sum(x['two_turn_attacks'] > 0 for x in back) == 30
    assert sum(x['visits'] > 0 for x in back) == sum(x['own_visits'] for x in back) == 56
    assert all(x['visits'] == x['own_visits'] for x in back)
    quiet = [r for r in back if r['same_order'] and r['equal_distance']
             and not r['hp_change'] and not r['two_turn_attacks']]
    unexplained = [r for r in quiet if not r['visits'] and r['claims_first'] == r['claims_back'] == '0']
    assert len(quiet) == 80 and len(unexplained) == 67
    assert sum(x['round'] in reserve for x in unexplained) == 51
    assert Counter(r['oep'] for r in unexplained) == {
        'oep_accepted': 4, 'routine_bypass': 27, 'no_cluster_context': 36}
    assert [(x['unit'], x['redundant_decision']) for x in back if x['redundant_decision'] != '-'] == [('1024', '131')]
    print('returns', len(back), 'of', total, 'quiet without tile visits or claims', len(unexplained))
    print('world', len(turns), 'handovers', len(actions), 'settled', len(shots), 'attacks')


def timing():
    def p(values, q):
        return sorted(values)[math.ceil(len(values) * q) - 1]

    tests = rows('tests')
    assert len(tests) == len({t['test'] for t in tests}) == 40
    assert all(float(t['off']) >= 0 and (t['on'] == 'standalone_pass' or float(t['on']) >= 0) for t in tests)
    profile = rows('profiles')
    trials = rows('trials')
    fields = 'stage seq live seed surge ply1 replay ply2 ply3 hit1 hitdeep rank first step dst kind'.split()
    counts = group(profile, 'flag', 'group', 'arm')
    assert len(profile) == 18 and len(counts) == 8
    for label in ('timing', 'limits'):
        off = [counts['OFF', label, arm][0]['response_sha256'] for arm in ('before', 'after')]
        assert off[0] == off[1]
        for mode, arm in enumerate(('before', 'after')):
            selected = [r for r in trials if r['mode'] == str(mode)
                        and (r['stage'] == 'boundaries') == (label == 'limits')]
            canonical = ''.join('\t'.join('1' if k == 'live' else r[k] for k in fields) + '\n' for r in selected)
            for measurement in counts['ON', label, arm]:
                assert measurement['response_sha256'] == digest(canonical)
                assert int(measurement['samples']) == len(selected)
    costs = rows('cost')
    assert len(costs) == 3744
    by_batch = group(costs, 'arm', 'batch')
    for x in profile:
        if x['flag'] == 'ON' and x['group'] == 'timing':
            data = by_batch[x['arm'], x['batch']]
            times = [int(r['ns']) for r in data]
            assert len(times) == 312 and all(r['order'] == x['order'] for r in data)
            assert as_int(x, 'p50_ns p95_ns max_ns') == (p(times, .50), p(times, .95), max(times))
    both = {}
    for (arm,), data in group(costs, 'arm').items():
        by_input = group(data, 'stage', 'seq')
        assert len(by_input) == 312 and all(len(t) == 6 for t in by_input.values())
        times = [int(r['ns']) for r in data]
        both[arm] = {k: median(int(x['ns']) for x in v) for k, v in by_input.items()}
        print(arm, 'ns P50 P95 max', p(times, .50), p(times, .95), max(times))
    changes = [v - both['before'][k] for k, v in both['after'].items()]
    assert sum(x > 0 for x in changes) == 88 and max(changes) == 53050
    assert [both[arm]['standard', '99'] for arm in ('before', 'after')] == [65400, 118450]
    pairs = group(costs, 'stage', 'seq', 'batch')
    spent = {k: {r['arm']: int(r['ns']) for r in entries} for k, entries in pairs.items()}
    delta = {k: x['after'] - x['before'] for k, x in spent.items()}
    assert len(delta) == 1872 and sum(x > 0 for x in delta.values()) == 806
    assert max(delta.values()) == delta['adjacent', '49', '2'] == 1310300


def clients():
    cfg = json.loads((root / 'choice47-build.json').read_text(encoding='utf8'))
    assert cfg['head'] == 'bea5a25eca2987f052f1d4b2c709bb0d0a1b6f67'
    assert cfg['config'] == {'enhanced_GU': '11', 'comparison_nodes': 96, 'save_version': 29}
    assert cfg['sha256']['1805-Android.apk'] == cfg['android']['signed_apk_on_device']
    assert cfg['sha256']['1805-Windows/TheaterDesk.exe'] == cfg['windows']['executable']
    assert cfg['android']['libraries']['lib/arm64-v8a/libew4_android.so'] == cfg['android']['loaded_arm64']
    assert not cfg['physical_phone_verified'] and not cfg['long_run_includes_this_revision']
    active = rows('activation')
    assert all(t['mask'] == '3' and int(t['sequence']) == i for i, t in enumerate(active, 1))
    assert Counter(t['mode'] for t in active) == {'normal': 44, 'fast': 46}
    assert Counter(t['event'] for t in active) == {'u_considered': 64, 'g_field': 26}
    assert active == rows('activation', 'diversity45')
    old = {r['source']: r for r in rows('saves', 'diversity45')}
    new = {r['source']: r for r in rows('saves')}
    assert new.keys() == old.keys() and len(new) == 11 and all(r['version'] == '29' for r in new.values())
    assert all(old[k] == new[k] for k in old if k.startswith('win'))
    for r in rows('viewport'):
        key = 'arm/' + r['name'] + '.ew4save'
        assert old[key]['generation'] == r['previous_generation'] and new[key]['generation'] == r['generation']
        assert (old[key]['sha256'] == new[key]['sha256']) == (r['raw'] == '1')
        assert as_int(r, 'state battle_rng platform_rng strategy_rng reencoded') == (1,) * 5
    assert totals(rows('viewport'), 'raw state reencoded') == (2, 7, 7)
    checks = rows('checks')
    assert len(checks) == 7 and sum(x['prompt'] == 'prompt=1' for x in checks) == 3
    for t in checks:
        assert t['version'] == 'v=29' and t['decoded_round'] == 'R=' + t['round'] and t['seat'] == 'seat=2'
        for k in ('game_state', 'position', 'turn', 'battle_rng', 'platform_rng', 'strategy_rng'):
            assert t[k].endswith('=1')
    print('clients', len(active), 'events', len(new), 'save fingerprints', len(checks), 'state comparisons')


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Run without -O to enable validation')
    regression = rows('regression')
    assert [(x['arm'], x['result']) for x in regression] == [
        ('dd3380a', 'fail'), ('intermediate', 'fail'), ('bea5a25', 'pass')]
    examples(decision_tables())
    world()
    timing()
    clients()
    print('choice47 OK')
