"""Export #92 evidence from the already recorded arms without running a game.

Usage: collect-choice47.py STUDY_ROOT EMPTY_EXPORT_DIRECTORY
The local raw snapshots and signed clients are never copied here.
"""
import csv
import hashlib
import re
import runpy
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIELDS = ('seq seat anchor mode friends enemies seed surge ply1 replay ply2 ply3 hit1 hitdeep '
          'physical distinct mid mid_unique extra pop pooled finals effective protect safeguards '
          'union eligible kept_pool kept_draws kept_deep kept_final rank winner same first step '
          'dst kind us added movement_savings with_followup inactive_genes').split()
ACTIONS = ('round arm tick seat delegated unit src dst command card accepted anchor target sector '
           'mission before after src_hp embarked opp_id opp_country opp_hp host site self_loss '
           'other_loss splash claims cities ports uid_match prior_followup next_followup via '
           'assigned reserve guard legal attackable oep').split()


def sha(f):
    with f.open('rb') as src:
        return hashlib.file_digest(src, 'sha256').hexdigest()


def lines(f):
    return f.read_text(encoding='utf-8-sig').splitlines()


def read(f):
    return list(csv.DictReader(lines(f), delimiter='\t'))


def emit(dest, label, data):
    with (dest / ('choice47-' + label + '.tsv')).open('x', encoding='utf8', newline='') as f:
        wr = csv.DictWriter(f, data[0].keys(), delimiter='\t', lineterminator='\n')
        wr.writeheader()
        wr.writerows(data)


def observe(stream, stage, turn=None, ticks=None):
    key = '-'
    decisions = []
    for line in stream:
        parts = line.split('\t')
        if parts[0] == 'CASE':
            key = ','.join(parts[1:])
            continue
        if parts[0] != 'S':
            assert parts[0] in ('INPUT', 'END', 'NONE')
            continue
        t = dict(zip(FIELDS, parts[1:], strict=True))
        t['observer_us'] = t.pop('us')
        i = int(t['seq']) - 1
        assert i == len(decisions) // 2 and int(t['mode']) == len(decisions) % 2
        if ticks is None:
            assert key != '-'
            meta = dict(inputs=key)
        else:
            v = ticks[i]
            assert (t['seat'], t['anchor']) == (v['seat'], v['anchor'])
            assert (t['kind'] == '-1') == (v['oep'] == 'oep_wait_fallback')
            if t['kind'] != '-1' and t['mode'] == '0':
                assert (t['kind'], t['first'], t['step']) == (v['plan_kind'], v['src'], v['dst'])
            meta = {k: v[k] for k in ('round', 'tick', 'unit', 'via', 'target', 'sector', 'mission',
                                      'assigned', 'reserve', 'legal', 'attackable', 'oep', 'command', 'mode')}
            meta['tick_mode'] = meta.pop('mode')
            assert meta['round'] == turn
        decisions.append(dict(stage=stage, **meta, **t))
    if ticks is not None:
        assert len(decisions) == 2 * len(ticks)
    return decisions


def record(p, dest):
    old = {(z['round'], z['arm']): z for z in read(HERE / 'diversity45-rounds.tsv')}
    frozen = p / 'pre47.tsv'
    sources = p / 'choice47-inputs.tsv'
    assert sha(frozen) == '5f5f92cbe4a060d005cfdf71d5b8fff0275e6b5e372014308117cf980a3c62e7'
    assert sha(sources) == 'a7af7212aaacce19815bfcae0d9011c4af69eb15707e976cba8d88c9affac1e3'
    emit(dest, 'pre', read(frozen))
    emit(dest, 'inputs', read(sources))
    rounds, actions, pairs = [], [], []
    for item in read(sources):
        turn = item['round']
        label = 'r' + turn
        baseline = old[item['prior_round'], 'after']
        assert item['prior_end_sha256'] == baseline['end_sha256']
        assert sha(p / 'inputs' / (label + '.ew4save')) == item['source_sha256']
        raw = {}
        for policy in ('original', 'fixed'):
            d = p / policy
            log = lines(d / (label + '.log'))
            tbl = d / (label + '.tsv')
            data = read(tbl)
            assert log[0].startswith('INPUT\t29\t' + turn + '\t')
            end = log[-1].split('\t')
            assert end[0:2] == ['END', 'round_boundary'] and end[5] == '0'
            assert int(end[2]) == len(data) and end[3] == end[4]
            raw[policy] = sha(tbl), sha(d / (label + '.ew4save')), log[0], log[-1]
            if policy == 'original':
                ticks = [r for r in data if r['mode'] in ('3', '6') and r['oep'].startswith('oep_')]
                pairs.extend(observe(log, item['stage'], turn, ticks))
            else:
                assert len(log) == 2
        assert raw['original'] == raw['fixed']
        assert all(r['round'] == turn and int(r['tick']) == i for i, r in enumerate(data, 1))
        assert all(r['accepted'] != '0' and int(r['nodes']) <= 96 for r in data)
        assert all(r['same_rng'] == '1' for r in data if r['mode'] in ('3', '6'))
        done = [r for r in data if r['accepted'] == '1']
        issued = [r for r in data if r['mode'] == '3']
        assert len(done) == len(issued) == int(end[4])
        for order, result in zip(issued, done):
            assert all(order[k] == result[k] for k in ('seat', 'unit', 'command', 'src', 'dst', 'card'))
            assert int(order['tick']) + 1 == int(result['tick'])
            act = {k: result[k] if k != 'arm' else 'both' for k in ACTIONS}
            for name in ('money', 'industry', 'food'):
                act[name] = int(result[name + '1']) - int(result[name + '0'])
            actions.append(act)
        states = [log[0].split('\t')[-3:]] + [[r[k] for k in ('battle', 'strategy', 'platform')] for r in data]
        assert states[-1] == end[-3:]
        transitions = [sum(a[i] != b[i] for a, b in zip(states, states[1:])) for i in range(3)]
        path = '\n'.join('\t'.join(x) for x in states).encode('ascii')
        rounds.append(dict(stage=item['stage'], round=turn, steps=len(data), submitted=len(issued),
                           settled=len(done), refusals=end[5], reviews=sum(int(r['reviews']) for r in data),
                           nodes=sum(int(r['nodes']) for r in data), peak=max(int(r['nodes']) for r in data),
                           waiting=sum(r['mode'] == '6' for r in data), oep=len(ticks), battle=transitions[0],
                           strategy=transitions[1], platform=transitions[2], planning_rng_changes=0,
                           rng_path=hashlib.sha256(path).hexdigest(), original_log=raw['original'][0],
                           fixed_log=raw['fixed'][0], original_end=raw['original'][1], fixed_end=raw['fixed'][1]))
    emit(dest, 'rounds', rounds)
    emit(dest, 'decisions', pairs)
    emit(dest, 'actions', actions)
    codes = {int(t['seat']): t['code'] for t in read(HERE / 'diversity45-countries.tsv')}
    match = runpy.run_path(str(HERE / 'diversity45-exchanges.py'))['matchups']
    emit(dest, 'exchanges', match(actions, codes))
    trials = []
    for group in ('standard', 'adjacent', 'boundaries'):
        trials += observe(lines(p / ('final-test-' + group + '.tsv')), group)
    emit(dest, 'trials', trials)
    traces = []
    for arm in ('before', 'after'):
        traces.extend(dict(arm=arm, **r) for r in read(p / ('act-' + arm + '.tsv')))
    emit(dest, 'settle', traces)
    emit(dest, 'seeds', read(p / 'choice47-seeds.tsv'))
    tests = {}
    for flavor in ('ON', 'OFF'):
        tests[flavor] = {}
        for line in lines(p / ('ctest-' + flavor + '.log')):
            m = re.search(r'Test\s+#\d+:\s+(\S+)\s+\.+\s+Passed\s+([0-9.]+) sec', line)
            if m:
                assert m[1] not in tests[flavor]
                tests[flavor][m[1]] = m[2]
    assert set(tests['OFF']) - set(tests['ON']) == {'oep-tactics'}
    assert 'All OEP tactical tests passed.' in lines(p / 'strike-green.log')
    tests['ON']['oep-tactics'] = 'standalone_pass'
    emit(dest, 'tests', [dict(test=t, on=tests['ON'][t], off=tests['OFF'][t])
                         for t in sorted(tests['OFF'])])
    print(len(pairs) // 2, 'world decisions', len(trials) // 2, 'directed', len(actions), 'commands')


if __name__ == '__main__':
    source, output = map(Path, sys.argv[1:])
    output.mkdir()
    record(source, output)
