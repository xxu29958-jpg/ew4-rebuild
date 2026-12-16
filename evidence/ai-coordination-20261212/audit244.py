"""Read emitted receipts. No private save, world identity or game call is needed by receipts244.cpp."""
from pathlib import Path
import sys
import json
if not __debug__:
    raise RuntimeError('assertions required')
x = Path(sys.argv[1])
tag, more = sys.argv[2:4]
from collections import Counter, defaultdict
import csv

def split(f):
    groups = {}
    with f.open(encoding='utf8') as stream:
        for line in stream:
            row = line.rstrip('\n').split('\t')
            if row[0] == 'I':
                key = row[1]
                groups[key] = defaultdict(list)
            groups[key][row[0]].append(row[1:])
    return groups

def read(f):
    return {i['key']: i for i in csv.DictReader(f.open(encoding='utf8'), delimiter='\t')}
record = read(x / (tag + '.tsv'))
after = split(x / (tag + '.events'))
e = split(x / (tag + '.tsv.stderr'))
assert record.keys() == e.keys() == after.keys()

def panels(stream):
    supplied = 0
    for key, p in stream.items():
        issued = {}
        for row in p['C']:
            root, n, bill, fee, foe, zone, after, score, best, msg, *options = row
            ret = {}
            for option in options:
                kind, u, src, dest, eta, v, idle = option.split(',')
                if kind == 'hold_line':
                    assert not ret and int(idle) and (v == after)
                    act = ('hold',)
                else:
                    act = (kind, u, src, dest)
                    assert int(u) != 0 and int(eta) < 99 and (not int(idle))
                assert act not in ret
                ret[act] = int(v)
            assert max(ret.values()) == int(score)
            assert (root, n) not in issued
            issued[root, n] = (int(bill), msg, ret, foe, zone, int(fee))
        pool = defaultdict(list)
        for t, root, payer, n, orig, co, rx, val, wt, cost, info, cap in p['B']:
            b = int(orig)
            if int(rx):
                ob, signal, menus, kind, sector, paid = issued[payer, n]
                assert ob == b
            else:
                signal, menus, kind, sector, paid = ('', {('hold',): b}, 'none', '-', 0)
            returns = {key: min(v, b) for key, v in menus.items()}
            assert int(co) == max(returns.values())
            pool[int(t), root].append((int(n), signal, returns, int(val), (float(wt), int(cost), int(info), int(cap)), kind, sector, paid))
        for (level, cand), v in pool.items():
            assert [t[0] for t in v] == list(range(len(v)))
            assert len({t[4] for t in v}) == 1
            yield (key, level, cand, v)

def holds(rows, key):
    groups = {}
    for t in rows:
        opts = {u for u, v in t[2].items() if v == max(t[2].values())}
        if key(t) in groups:
            groups[key(t)] &= opts
        else:
            groups[key(t)] = opts
    return all(groups.values())
ex = split(x / (more + '.tsv.stderr'))
extra = read(x / (more + '.tsv'))
assert all((all((t[k] == record[q][k] for k in t if k not in ('ns', 'export_ns'))) for q, t in extra.items()))
assert all((t == after[q] for q, t in split(x / (more + '.events')).items()))
assert all((all((t[k] == e[q][k] for k in ('I', 'B', 'C'))) for q, t in ex.items()))

def enriched():
    for q, p in e.items():
        xx = defaultdict(dict)
        for producer, n, idx, miss, ans, spent, low, count in ex.get(q, {}).get('X', []):
            assert int(idx) == len(xx[producer, n])
            xx[producer, n][int(idx)] = (int(miss), int(ans), int(spent), int(low), int(count))
        raw = {(v[0], v[1]): v for v in p['C']}
        bank = {(root, n): (payer, n) for t, root, payer, n, *_ in p['B'] if t == '4'}
        cache = set()
        for q, t, c, rs in panels({q: p}):
            if t != 4:
                continue
            outs = []
            for n, s, m, v, w, f, b, fee in rs:
                pk = bank[c, str(n)]
                if len(m) == 1:
                    pay = {u: v for u in m}
                else:
                    cache.add(pk)
                    pay = {}
                    used = 0
                    assert set(xx[pk]) == set(range(len(m)))
                    for j, (u, h) in enumerate(m.items()):
                        miss, score, spent, low, count = xx[pk][j]
                        v3 = int(raw[pk][10 + j].split(',')[5])
                        if miss:
                            assert count >= 0 and spent >= count and (score == h - max(0, v3 - low) // 2)
                        else:
                            assert score == v and spent == 0 and (count == -1)
                            used += 1
                        assert score <= h
                        pay[u] = score
                    assert used == 1
                outs.append((n, s, pay, v, w, f, b, fee))
            yield (q, c, rs, outs)
        assert set(xx) == cache
from itertools import product
from math import floor, ceil

def truncate(n, d):
    return n // d if n >= 0 else -(-n // d)

def objective(v, w):
    # Numerical reference on this support only. Native arithmetic is checked separately.
    n = len(v)
    m = truncate(sum(v), n)
    t = truncate(sum((sorted(v)[i // 4] for i in range(n))), n)
    wt, cost, inf, cap = w
    mix = m + (t - m) * wt if m * t > 0 else (1 - wt) * m + wt * t
    score = (floor(mix + 0.5) if mix >= 0 else ceil(mix - 0.5)) - cost + min(inf, cap)
    return (m, t, score)
modes = {'blind': lambda p: (), 'areas': lambda p: tuple((r.split(',')[0] for r in p[1].split(';') if r)), 'delta': lambda p: p[1], 'draw': lambda p: p[0]}

def view(rr, mode):
    bank = {}
    for p in rr:
        label = mode(p)
        bank.setdefault(label, len(bank))
    return [bank[mode(p)] for p in rr]

def price(rr, mode):
    indexes = view(rr, mode)
    menus = {}
    for g, p in zip(indexes, rr):
        have = {i for i in p[2] if i[0] != 'depth_fallback'}
        if g not in menus:
            menus[g] = have
        else:
            menus[g] &= have
    ys = []
    if mode == modes['draw']:
        ys = [objective([max((v for i, v in p[2].items() if i[0] != 'depth_fallback')) for p in rr], rr[0][4])[2]]
    else:
        for policy in product(*menus.values()):
            ys.append(objective([p[2][policy[g]] for g, p in zip(indexes, rr)], rr[0][4])[2])
    return (max(ys, default=None), len(ys))

def analyze(fields):
    out = {}
    for q, c, rs, full in fields:
        row = after[q]['R'][int(c)]
        assert row[6] == '4'
        o = objective([p[3] for p in full], rs[0][4])
        assert tuple((int(row[i]) for i in (10, 11, 13))) == o, (q, c, row, o, rs[0][4])
        best = record[q]['choice'] == row[0]
        partial = []
        for p in rs:
            n = p[0]
            pr = next((t[2] for t in e[q]['B'] if t[0] == '4' and t[1] == c and (t[3] == str(n))))
            if len(p[2]) == 1:
                i = next(iter(p[2]))
            else:
                idx, = [int(l[2]) for l in ex[q]['X'] if l[0] == pr and l[1] == str(n) and (l[3] == '0')]
                i = list(p[2])[idx]
            assert full[n][2][i] == p[3], (q, c, i)
            partial.append((*p[:2], {i: p[3]}, *p[3:]))
        item = {'winner': best, 'native': o[2]}
        for seq, data in [('s3', rs), ('paid', partial), ('s4', full)]:
            for name, fn in modes.items():
                z, count = price(data, fn)
                item[seq + '_' + name] = z
                item[seq + '_' + name + '_n'] = count
        item['early'] = sum((next(iter(t[2]))[0] == 'depth_fallback' for t in partial))
        out[q, c] = item
    return out

def tables(groups):
    for root, (q, c, rs, full) in enumerate(groups):
        picked = []
        for n, sg, menu, v, *rest in rs:
            if len(menu) == 1:
                col = next(iter(menu))
            else:
                key, = [t[2] for t in e[q]['B'] if t[0] == '4' and t[1] == c and (t[3] == str(n))]
                idx, = [int(l[2]) for l in ex[q]['X'] if l[0] == key and l[1] == str(n) and (l[3] == '0')]
                col = list(menu)[idx]
            assert full[n][2][col] == v
            picked.append(col)
        actions = sorted({i for p in rs for i in p[2] if i[0] != 'depth_fallback'})
        for timing in ('s3', 'paid', 's4'):
            for name in ('blind', 'areas', 'delta'):
                labels = view(rs, modes[name])
                cells = []
                for n, sg, menu, v, *rest in rs:
                    row = [labels[n]]
                    for i in actions:
                        if i not in menu:
                            row.extend([-1, 0])
                        elif timing == 's3':
                            row.extend([1, menu[i]])
                        elif timing == 's4' or i == picked[n]:
                            row.extend([1, full[n][2][i]])
                        else:
                            row.extend([0, menu[i]])
                    cells.append(row)
                yield (f'{root}_{timing}_{name}', len(rs), len(actions), 96, *rs[0][4], *(i for row in cells for i in row))

def emit(groups):
    return ''.join((' '.join(map(str, line)) + '\n' for line in tables(groups)))

def audit(groups, lines):
    data = analyze(groups)
    score = Counter()
    measured = {}
    for entry, recorded in zip(tables(groups), lines, strict=True):
        k, paid, upper, bill, finished, certified, ties, *pending = recorded.split()
        assert k == entry[0]
        idx, kind, mode = k.split('_')
        q, c, rs, full = groups[int(idx)]
        actual = data[q, c]
        val = None if paid == '-' else int(paid)
        high = int(upper)
        label = kind + '_' + mode
        assert val == actual[label] and int(bill) == actual[label + '_n'] and int(finished)
        final = actual['s4_' + mode]
        assert kind == 's3' or ((val is None or val <= final) and high >= final)
        score[label + '_eval'] += int(bill)
        score[label + '_ties'] += int(ties) > 1
        if kind == 'paid':
            fields = [list(map(int, p.split(','))) for p in pending]
            score[mode + '_decided'] += int(certified)
            score[mode + '_has_value'] += int(val is not None and high == val)
            score[mode + '_gap_groups'] += len(pending)
            score[mode + '_gap_cells'] += sum((f[2] for f in fields))
            score[mode + '_cut_cells'] += sum((f[2] for f in fields if val is not None and f[3] < val))
            score[mode + '_unpriced'] += int(val is None)
            if int(certified):
                assert final == val
            measured[q, c, mode] = (val, high, int(certified))
        else:
            assert int(certified) and high == val and (not pending)
    competitions = defaultdict(dict)
    for (q, c), d in data.items():
        competitions[q][c] = d
    for q, finalists in competitions.items():
        w, = [c for c, u in finalists.items() if u['winner']]
        for label in ('native', 's3_blind', 's3_areas', 's3_delta', 's3_draw', 's4_blind', 's4_areas', 's4_delta', 's4_draw'):
            high = max((t[label] for t in finalists.values()))
            score[label + '_loses'] += finalists[w][label] < high
            score[label + '_joint'] += sum((d[label] == high for d in finalists.values())) > 1
            score[label + '_diff'] += sum((d[label] != d['native'] for d in finalists.values()))
        for mode in ('blind', 'areas', 'delta'):
            lo = measured[q, w, mode][0]
            others = [measured[q, c, mode][1] for c in finalists if c != w]
            score[mode + '_strict'] += lo is not None and all((lo > u for u in others))
            score[mode + '_multi'] += len(others) > 0
            score[mode + '_competitive'] += sum((lo is None or h >= lo for h in others))
    return dict(score)

def tally(values):
    return list(map(sum, zip(*(map(int, v) for v in values), strict=True)))

def statistics(groups, stats):
    by_root = defaultdict(dict)
    for (q, c), d in analyze(groups).items():
        by_root[q][c] = d
    changes = Counter()
    for q, allrows in by_root.items():
        allowed = {i for i, p in enumerate(after[q]['R']) if p[6] == '4'}
        assert {int(k) for k in allrows} == allowed

        def leaders(label):
            maximum = max((i[label] for i in allrows.values()))
            return {k for k, p in allrows.items() if p[label] == maximum}
        for stage in ('s3', 's4'):
            for mode in modes:
                changes[stage + '_' + mode] += leaders(stage + '_' + mode) != leaders('native')
    fates = Counter()
    for q, c, rs, out in groups:
        for p in out:
            for i, v in p[2].items():
                fates[i[0]] += 1
                if i[0] == 'depth_fallback':
                    assert v < p[3]
    assert len(by_root) == len(record)
    assert all((0 < int(i['nodes']) <= 96 and i['rng0'] == i['rng1'] for i in record.values()))
    assert all((z['T'][0][2] == 'staged_shared_panel_ply4' for z in after.values()))
    winners = [(q, c) for (q, c), d in analyze(groups).items() if d['early']]
    assert not winners
    spent = [i for y in ex.values() for i in y['X'] if int(i[3])]
    return dict(roots=len(record), plans=len(groups), tally=stats, sets=dict(changes), menus=dict(fates), team=sum((int(t['nodes']) for t in record.values())), meter=tally((t['G'][0] for t in after.values())), shadow=[len(spent), sum((int(y[5]) for y in spent)), sum((int(y[7]) for y in spent))], shadow_meter=tally((l for v in ex.values() for l in v['G'])), helped_rows=sum((max(p[2].values()) > p[3] for q, c, rs, out in groups for p in out)), differing=[sum((not holds(out, fn) for q, c, rs, out in groups)) for fn in modes.values()])

def check_original(k):
    before = split(k / 'base.events')
    start = read(k / 'base.tsv')
    assert all((all((t[f] == start[q][f] for f in t if f not in ('ns', 'export_ns'))) for q, t in record.items()))
    assert all((t.keys() == before[q].keys() and all((t[p] == before[q][p] for p in t if p != 'G')) for q, t in after.items()))
    v = tally((t['G'][0] for t in after.values()))
    prior = tally((before[q]['G'][0] for q in after))
    return dict(diff=[i - j for i, j in zip(v, prior, strict=True)], changed=sum((t['G'] != before[q]['G'] for q, t in after.items())), replay=sum((int(v['nodes']) for v in extra.values())))

def needed(groups, lines, select=False):
    # Count a missing evaluation once if any competitive recipient still needs it.
    requests = {}
    for text in lines:
        k, paid, upper, bill, finished, certified, ties, *pending = text.split()
        idx, kind, mode = k.split('_')
        if kind == 'paid' and mode == 'delta':
            q, c, rs, full = groups[int(idx)]
            requests[q, c] = (None if paid == '-' else int(paid), [tuple(map(int, p.split(','))) for p in pending])
    full_cost = {(q, p, n, int(j)): int(cost) for q, y in ex.items() for p, n, j, missing, v, cost, *_ in y['X'] if int(missing)}
    claim = [set(), set(), set()]
    best = {}
    for (key, c), (v, pending) in requests.items():
        if v is not None:
            best[key] = max(best.get(key, v), v)
    for q, c, rs, full in groups:
        actions = sorted({i for p in rs for i in p[2] if i[0] != 'depth_fallback'})
        labels = view(rs, modes['delta'])
        paid, pending = requests[q, c]
        sources = {int(t[3]): t[2] for t in e[q]['B'] if t[0] == '4' and t[1] == c}
        for g, j, m, cap in pending:
            rows = [(q, sources[n], str(n), list(rs[n][2]).index(actions[j])) for n, l in enumerate(labels) if l == g]
            cells = set(rows) & full_cost.keys()
            assert len(cells) == m
            claim[0].update(cells)
            if paid is None or cap >= paid:
                claim[1].update(cells)
            if q not in best or cap >= best[q]:
                claim[2].update(cells)
    assert claim[2] <= claim[1] <= claim[0] <= full_cost.keys()
    if select:
        return claim[2]
    return [[len(pool), sum((full_cost[i] for i in pool))] for pool in claim]

def selectively(groups, cells):
    for entry in tables(groups):
        k, n, width, *_ = entry
        idx, kind, mode = k.split('_')
        if (kind, mode) != ('paid', 'delta'):
            continue
        q, c, rs, full = groups[int(idx)]
        actions = sorted({i for p in rs for i in p[2] if i[0] != 'depth_fallback'})
        sources = {int(t[3]): t[2] for t in e[q]['B'] if t[0] == '4' and t[1] == c}
        row = list(entry)
        for j, p in enumerate(rs):
            for col, action in enumerate(actions):
                at = 8 + j * (1 + 2 * width) + 1 + 2 * col
                if row[at] != 0:
                    continue
                ref = (q, sources[j], str(j), list(p[2]).index(action))
                if ref not in cells:
                    continue
                row[at:at + 2] = [1, full[j][2][action]]
        yield row

def certified(groups, lines, subset):
    previous = [t.split() for t in lines if '_s4_delta ' in t]
    issued = defaultdict(list)
    count = 0
    for i, (actual, line) in enumerate(zip(previous, subset, strict=True)):
        key, price, high, bill, finished, decided, ties, *_ = line.split()
        assert key == f'{i}_paid_delta' and actual[0] == f'{i}_s4_delta'
        q, c, rs, full = groups[i]
        count += int(bill)
        issued[q].append((int(actual[1]), None if price == '-' else int(price), int(high), int(decided), int(ties), int(actual[6])))
    for forks in issued.values():
        target = max((k[0] for k in forks))
        assert any((b == target for a, b, *_ in forks))
        for exact, score, ceiling, done, ties, full in forks:
            assert (score is None or score <= exact) and exact <= ceiling
            if ceiling >= target:
                assert done and score == exact == target and (ties == full)
    return [len(issued), count]

def run():
    groups = list(enriched())
    if len(sys.argv) == 4:
        print(emit(groups), end='')
    else:
        lines = Path(sys.argv[4]).read_text(encoding='utf8').splitlines()
        stats = audit(groups, lines)
        if len(sys.argv) >= 6 and sys.argv[5] == 'select':
            for row in selectively(groups, needed(groups, lines, True)):
                print(*row)
            return
        out = statistics(groups, stats)
        out['required'] = needed(groups, lines)
        if len(sys.argv) > 5:
            out['checked'] = certified(groups, lines, Path(sys.argv[5]).read_text(encoding='utf8').splitlines())
        if len(sys.argv) == 7:
            out['compare'] = check_original(Path(sys.argv[6]))
        print(json.dumps(out, sort_keys=True))
if __name__ == '__main__':
    run()
