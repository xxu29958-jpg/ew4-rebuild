"""Offline review of #93. Reads public tables only. Never opens a save or starts the game."""
import csv
import hashlib
import json
import math
import runpy
import statistics
from collections import Counter, defaultdict
from pathlib import Path

if not __debug__:
    raise RuntimeError("Use normal Python, without -O")
base = Path(__file__).resolve().parent
here = base if (base / 'choice47-actions.tsv').exists() else Path('evidence/ai-coordination-20261212')


def table(name):
    path = (here / name if name.startswith(('choice47-', 'diversity45-')) else base / ('transport48-' + name))
    with path.with_suffix('.tsv').open(encoding='utf8', newline='') as f:
        data = list(csv.DictReader(f, delimiter='\t'))
    assert data and all(None not in r and None not in r.values() for r in data)
    return data


def doc(name):
    return json.loads((base / ('transport48-' + name + '.json')).read_text(encoding='utf8'))


def buckets(data, keys):
    result = defaultdict(list)
    for row in data:
        result[tuple(row[k] for k in keys.split())].append(row)
    return result


def same(left, right, keys):
    for k in keys.split():
        assert left[k] == right[k], (k, left[k], right[k])


def sumcol(data, col):
    return sum(int(row[col]) for row in data)


def follows(move, later, cmd='4'):
    return (later['round'] == move['round'] and later['seat'] == move['seat'] and
            int(later['tick']) == int(move['tick']) + 2 and later['unit'] == move['unit'] and
            later['command'] == cmd and move['dst'] == later['src'] and later['accepted'] == '1' and
            (cmd != '4' or (later['dst'] == move['dst'] and later['card'] == '46')))


def archive():
    history = table('choice47-actions')
    assert len(history) == 4483
    moves = [(v, history[i + 1]) for i, v in enumerate(history) if v['next_followup'] == '4']
    hits = [(v, history[i + 1]) for i, v in enumerate(history) if v['next_followup'] == '3']
    assert len(hits) == 195 and all(follows(m, x, '3') for m, x in hits)
    initial = {r['round']: r['source_sha256'] for r in table('choice47-inputs')}
    late = {(v['round'], v['tick']): v for v in table('ledger')}
    pre = table('pre')
    assert len(pre) == len(moves) == len(late) == 56
    for (m, x), s in zip(moves, pre):
        same(s, m, 'round seat unit src dst')
        assert s['source_sha256'] == initial[m['round']] and s['move_tick'] == m['tick']
        assert m['command'] == '1' and m['card'] == '46' and m['accepted'] == '1'
        assert follows(m, x) == bool(int(s['paid']))
        end = late[m['round'], m['tick']]
        same(end, s, 'unit seat dst paid')
        assert end['still_here'] == '1' and end['owner'] == s['seat']
    assert sumcol(pre, 'paid') == 31
    assert sum(int(v['cash']) < int(v['price']) for v in late.values() if v['paid'] == '0') == 23
    assert Counter(v['stage'] for v in pre) == {'focus': 3, 'reserved': 38, 'archived': 15}
    assert all(v['paid'] == '1' for v in pre if v['stage'] == 'archived')
    stops = {}
    for m in pre:
        if m['paid'] == '0':
            stops[m['round']] = max(int(m['move_tick']), stops.get(m['round'], 0))
    assert sum(s + 1 for s in stops.values()) == 6863
    assert all((s['stage'] != 'archived') == (int(s['move_tick']) <= stops.get(s['round'], 0)) for s in pre)
    quotes = table('quotes')
    assert len(quotes) == 82
    result = {}
    for s, (x, y) in zip([v for v in pre if v['stage'] != 'archived'], zip(quotes[::2], quotes[1::2])):
        for v in (x, y):
            same(s, v, 'round move_tick unit seat src dst paid stage')
            assert v['place'] == v['affordable'] == '1' and v['cooldown'] == '0'
            assert int(v['industry']) >= int(v['price_industry'])
            assert (int(v['cash']) >= int(v['price'])) == (v['playable'] == v['paid'] == '1')
            assert v['playable'] == v['paid']
        same(x, y, 'payer cash industry price price_industry national_cash national_industry checkpoint_sha256')
        assert x['moved'] == '0' and y['moved'] == '1' and int(x['tick']) + 1 == int(y['tick'])
        assert x['move_tick'] == y['tick']
        if x['paid'] == '0':
            assert int(x['availability']) > 0
        result['r' + x['round'] + '-' + x['tick']] = x
    assert {k for k, v in result.items() if int(v['availability']) < 1} == {'r27-743', 'r27-1447'}
    assert len(result) == 41 and len({r['prefix_sha256'] for r in quotes}) == 5
    assert Counter((v['paid'], v['departure']) for v in result.values()) == {
        ('1', '0'): 9, ('1', '1'): 7, ('0', '0'): 13, ('0', '1'): 12}
    return result


def decisions(quotes):
    pairs = {v['case']: v for v in table('pairs')}
    assert set(pairs) == set(quotes) | {'r2-196'}
    offers = buckets(table('offers'), 'case arm')
    finalists = buckets(table('finalists'), 'case arm')
    flow = buckets(table('flow'), 'case arm')
    assert len(offers) == len(finalists) == len(flow) == 2 * len(pairs)
    ties = []
    for key, v in pairs.items():
        left, right = offers[key, 'before'], offers[key, 'after']
        assert len(left) == len(right)
        for l, r in zip(left, right):
            same(l, r, 'case index seat src target opponent aim proposed compatible try_transport score')
            if key in quotes and quotes[key]['paid'] == '1':
                assert dict(l, arm='after') == r
            else:
                assert r['transport'] == '0'
        prev = flow[key, 'before']
        curr = flow[key, 'after']
        assert prev[0]['rng'] == curr[0]['rng']
        if key in quotes:
            q = quotes[key]
            same(q, v, 'seat src unit planner sector mission target')
            assert q['dst'] == v['before_dst'] and q['distance'] == v['before']
            assert q['paid'] == str(int(v['outcome'] == 'paid'))
            assert v['before_card'] == '46' and v['before_next'] == '4'
            assert int(v['legal']) > 0
            if q['paid'] == '1':
                assert [dict(t, arm='after') for t in prev] == curr and len(curr) == 4
                assert curr[-1]['card'] == '46' and curr[-1]['accepted'] == '1' and curr[-1]['command'] == '4'
                assert int(curr[-1]['money0']) - int(curr[-1]['money1']) == int(q['price'])
            else:
                assert len(prev) == 2 and v['after_card'] == v['after_next'] == '-1'
                assert all(t['money0'] == t['money1'] for t in prev + curr)
                assert (v['outcome'] == 'wait') == (len(curr) == 1)
                if v['outcome'] == 'wait':
                    assert v['after_offers'] == '1' and v['after_mode'] == '6'
                elif v['outcome'] == 'redirect':
                    assert int(v['after_distance']) <= int(v['before']) < int(v['before_distance'])
                else:
                    assert v['outcome'] == 'move' and v['before_dst'] == v['after_dst']
        for arm, actions in [('before', prev), ('after', curr)]:
            held = finalists[key, arm]
            assert len(held) == int(v[arm + '_offers'])
            assert [int(item['index']) for item in held] == list(range(1, len(held) + 1))
            # The strategic rows follow other categories. A rejected direction cannot occupy one.
            admitted = [h for h in offers[key, arm] if h['blocked'] == '0']
            if admitted:
                for h, f in zip(admitted, held[-len(admitted):]):
                    same(h, f, 'seat src first second score')
            winner = max(held, key=lambda f: int(f['score']))
            assert winner['first'] == v[arm + '_dst'] == actions[0]['dst']
            assert winner['score'] == v[arm + '_score']
            assert actions[0]['mode'] == v[arm + '_mode'] and actions[0]['card'] == v[arm + '_card']
            if len({(f['first'], f['second']) for f in held if f['score'] == winner['score']}) > 1:
                ties.append((key, arm))
            assert all(t['same_rng'] == '1' and t['accepted'] != '0' for t in actions)
    assert ties == [('r27-1596', 'before'), ('r27-1596', 'after')]
    assert Counter(pairs[k]['outcome'] for k in quotes) == {'paid': 16, 'move': 13, 'redirect': 5, 'wait': 7}
    assert [sum(len(finalists[k, arm]) for k in quotes) for arm in ['before', 'after']] == [142, 120]
    print("41 decisions, 16 controls. Of 25 unaffordable plans: 13 moves, 5 redirects, 7 waits.")
    return pairs


def sig(rows):
    cols = ('seat unit src dst command card accepted opp_id opp_country self_loss other_loss splash '
            'claims cities ports money0 money1 industry0 industry1 food0 food1').split()
    text = ''.join('|'.join(v[c] for c in cols) + '\n' for v in rows)
    return hashlib.sha256(text.encode()).hexdigest()


def plays():
    seq = table('play')
    history = table('choice47-actions')
    acts = buckets(seq, 'round arm')
    reviews = buckets(table('national'), 'round arm')
    countries = {int(v['seat']): v['code'] for v in table('diversity45-countries')}
    matches = runpy.run_path(here / 'diversity45-exchanges.py')['matchups'](seq, countries)
    assert matches == table('exchanges')
    groups = buckets(matches, 'round arm')
    summary = table('rounds')
    assert len(acts) == len(summary) == len(reviews) == 8
    assert len(seq) == 2122
    for row in summary:
        key = row['round'], row['arm']
        data = acts[key]
        if key[0] != '2' and key[1] == 'before':
            old = [v for v in history if v['round'] == key[0] and int(v['tick']) >= int(row['first'])]
            assert len(data) == len(old)
            for l, r in zip(data, old):
                same(l, r, 'tick seat unit src dst command card accepted opp_id opp_country self_loss other_loss')
        assert all(t['accepted'] == '1' for t in data) and row['rejected'] == '0'
        assert all(int(l['tick']) < int(r['tick']) for l, r in zip(data, data[1:]))
        hits = [v for v in data if v['command'] in ('3', '10')]
        cards = [v for v in data if v['command'] == '4']
        planned = [(v, data[i + 1]) for i, v in enumerate(data) if v['next_followup'] == '4']
        assert all(v['command'] == '1' and v['card'] == '46' for v, _ in planned)
        paid = sum(follows(v, w) for v, w in planned)
        assert sig(hits) == row['hits_sha256'] and sig(cards) == row['cards_sha256']
        stats = dict(settled=len(data), hits=len(hits), next_transport=len(planned), paid=paid,
                     abandoned=len(planned) - paid, all_cards=len(cards),
                     transport_cards=sum(v['card'] == '46' for v in cards), reviews=len(reviews[key]),
                     max_nodes=max(int(v['nodes']) for v in reviews[key]), nodes=sumcol(reviews[key], 'nodes'))
        assert stats['max_nodes'] <= 96
        for k in 'self_loss other_loss splash claims cities ports'.split():
            stats[k] = sumcol(data, k)
        for k in 'money industry food'.split():
            stats[k] = sumcol(cards, k + '0') - sumcol(cards, k + '1')
        for k in 'mutual linked_later direct_reverse'.split():
            stats[k] = sumcol(groups[key], k)
        assert all(int(row[k]) == v for k, v in stats.items()), (key, stats)
    for old, new in zip(summary[::2], summary[1::2]):
        same(old, new, 'round first source_sha256')
        if old['round'] != '2':
            same(old, new, 'hits_sha256 hits cities ports claims all_cards transport_cards money industry food rng')
        assert new['abandoned'] == '0' and old['paid'] == new['paid']
    for r in ('27', '32', '37'):
        paid_orders = []
        for arm in ('before', 'after'):
            data = acts[r, arm]
            paid_orders.append([(v['seat'], v['unit'], v['dst']) for v, w in zip(data, data[1:])
                                if v['next_followup'] == '4' and follows(v, w)])
        assert paid_orders[0] == paid_orders[1]
    for arm, totals in [('before', [829, 32, 14, 18]), ('after', [823, 14, 14, 0])]:
        group = [v for v in summary if v['round'] != '2' and v['arm'] == arm]
        keys = 'settled next_transport paid abandoned hits self_loss other_loss linked_later direct_reverse'.split()
        assert [sumcol(group, k) for k in keys] == totals + [49, 353, 698, 11, 2]
    print("3 handovers. 18 abandoned offers removed. Identical 49 attacks. Challenge kept separate.")


def challenge(pairs):
    route = doc('route')
    q = route['payer'][0]
    assert q['cash'] == 36 < q['price'] == 40 < q['national'] == 130 and not q['playable']
    assert [v['tile'] for v in route['tile']] == [12071, 12073]
    assert all(min(v['visible_before'], v['visible_after']) > 0 and v['only_unit_diff'] for v in route['tile'])
    assert route['same_if_units_equal'][0]['game_state']
    assert all(route['same'][0][k] for k in ['turn', 'diplomacy', 'battle', 'strategy', 'platform'])
    assert route['input_matches'][0]['before_match']
    for ver in ['old', 'new']:
        assert [v['all'] for v in route[ver + '_state_match']] == [1, 1]
    assert route['windows_r2'][0]['all'] == 1 and route['windows_r3'][0]['all'] == 0
    assert {k: route['windows_r3'][0][k] for k in ('battle', 'strategy', 'platform')} == {
        'battle': 0, 'strategy': 1, 'platform': 1}
    x = pairs['r2-196']
    assert (x['before_dst'], x['after_dst'], x['before_score'], x['after_score']) == ('12073', '12071', '67', '60')
    cross = buckets(table('cross'), 'board')
    for board, target in [('before', '15320'), ('after', '14676')]:
        u, v = cross[board,]
        assert u['arm'] == 'before' and dict(u, arm='after') == v
        assert u['target'] == target and u['nodes'] == '96' and u['buy'] == '33'
    streams = table('streams')
    def jumps(arm, col):
        return [(v['tick'], v['unit'], v[col]) for v in streams
                if v['arm'] == arm and v[col + '_changed'] == '1']
    l, r = [jumps(a, 'battle') for a in ('before', 'after')]
    i = next(i for i, (s, t) in enumerate(zip(l, r)) if s[2] != t[2])
    assert (i, l[i][:2], r[i][:2]) == (25, ('368', '126'), ('366', '126'))
    assert [v[2] for v in jumps('before', 'strategy')] == [v[2] for v in jumps('after', 'strategy')]
    notes = table('challenge')
    data = {(v['arm'], v['tick']): v for v in table('play') if v['round'] == '2'}
    for v in notes:
        if v['accepted'] == '1':
            same(v, data[v['arm'], v['tick']], 'seat unit src dst command card opp_id self_loss other_loss')
    end = {(v['after'], v['tile']): v for v in route['end']}
    for i, owner, hp, cost in [(0, 0, 246, 55), (1, 2, 241, 76)]:
        assert end[i, 7015]['owner'] == owner and end[i, 7015]['unit'] == 0
        assert end[i, 7230]['hp'] == hp and end[i, 6797]['hp'] == 118
        attacks = [v for v in notes if v['arm'] == ('before', 'after')[i] and v['seat'] == '0'
                   and v['accepted'] == '1' and v['command'] == '3' and v['dst'] in ('7015', '7230')]
        assert sumcol(attacks, 'self_loss') == cost
        assert sumcol(attacks, 'other_loss') == 66 + 290 - hp
    print("Challenge. Four board/code combinations. First changed battle draw at KOR unit 126.")


def engineering(quotes, pairs):
    tests = table('tests')
    assert len([v for v in tests if v['result'] == 'pre_fix_failure']) == 2
    groups = [{v['item'] for v in tests if v['result'] == 'pass' and v['build'] == arm} for arm in ('ON', 'OFF')]
    assert len(groups[0]) == 22 and groups[0] == groups[1]
    timing = table('bench')
    assert len(timing) == 164
    for (case, build), (old, new) in buckets(timing, 'case build').items():
        assert case in quotes and old['arm'] == 'before' and new['arm'] == 'after'
        same(old, new, 'battle strategy')
        equal = build == 'OFF' or quotes[case]['paid'] == '1'
        assert (old['state_sha256'] == new['state_sha256']) == equal
        if equal:
            same(old, new, 'kind card source first second mode')
        for v in (old, new):
            ns = list(map(int, v['ns'].split(',')))
            assert len(ns) == (1 if build == 'OFF' else 6) and min(ns) > 0
            assert statistics.median(ns) == int(v['median_ns'])
            if build == 'ON':
                s = pairs[case]
                assert v['first'] == s[v['arm'] + '_dst'] and v['card'] == s[v['arm'] + '_card']
    tm = {}
    for arm in ['before', 'after']:
        data = [v for v in timing if v['build'] == 'ON' and v['arm'] == arm]
        tm[arm] = {v['case']: int(v['median_ns']) / 1e6 for v in data}
        seq = sorted(tm[arm].values())
        p95 = seq[math.ceil(.95 * len(seq)) - 1]
        print(arm, "median per case, ms. P50 %.4f P95 %.4f max %.4f" % (statistics.median(seq), p95, max(seq)))
    print("Largest median increase", max((round(tm['after'][k] - tm['before'][k], 5), k) for k in quotes))
    build = doc('build')
    assert build['head'] == 'c8312c2e01f2aea15dad55f9d373179ccedc6740'
    assert build['config'] == {'enhanced_GU': '11', 'comparison_nodes': 96, 'save_version': 29}
    assert build['windows']['executable'] == build['sha256']['1805-Windows/TheaterDesk.exe']
    assert build['android']['signed_apk_on_device'] == build['sha256']['1805-Android.apk']
    assert build['android']['loaded_arm64'] == build['android']['libraries']['lib/arm64-v8a/libew4_android.so']
    assert not build['long_run_includes_this_revision'] and not build['physical_phone_verified']
    assert len(set(build['windows_processes'])) == len(set(build['android_processes'])) == 2
    inputs = {v['source']: v['sha256'] for v in table('saves')}
    assert inputs['arm/r2attack.ew4save'] == doc('route')['new_input']
    old_inputs = {v['source']: v['sha256'] for v in table('choice47-saves')}
    assert old_inputs['arm/r2attack.ew4save'] == doc('route')['old_input']
    assert len(table('saves')) == 11 and all(v['version'] == '29' for v in table('saves'))
    assert len(table('checks')) == 7
    for c in table('checks'):
        assert all(c[k].endswith('=1') for k in ('position', 'turn', 'game_state', 'battle_rng', 'strategy_rng', 'platform_rng'))
    # Compare as UTF-8 / LF. Desktop and device receipts are also preserved in the local package.
    for path, digest in (
        (here / 'choice47-activation.tsv', 'de3e50e8ee8ccf6626eb957485bcb23d9c28aae349e7138656abd24077d1295a'),
        (base / 'transport48-checks.tsv', '4345b03546a2c4a3e322dd2c23b04206323d73c51a57e128a304f0fdfe391e5f'),
        (base / 'transport48-saves.tsv', 'f7489e2bbefc039f38fede2968e635e94d70aafd07ab02ba26c32166380d25fd'),
    ):
        assert hashlib.sha256(path.read_bytes().replace(b'\r\n', b'\n')).hexdigest() == digest
    events = table('choice47-activation')
    assert all(v['mask'] == '3' for v in events) and Counter(v['mode'] for v in events) == build['paired_modes']
    print("22 ON, 22 OFF, 41 unchanged OFF states, 90 client events and 7 state comparisons.")


def run():
    q = archive()
    p = decisions(q)
    plays()
    challenge(p)
    engineering(q, p)


if __name__ == '__main__':
    run()
