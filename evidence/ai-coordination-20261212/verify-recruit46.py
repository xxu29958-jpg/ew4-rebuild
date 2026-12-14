"""Verify the published observations without running the game. Optional argument: source run."""
import csv
import hashlib
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def read(name):
    with (ROOT/(name + '.tsv')).open(encoding='utf-8-sig', newline='') as f:
        data = list(csv.DictReader(f, delimiter='\t'))
    assert data and all(None not in r and None not in r.values() for r in data)
    return data


def table(suffix):
    return read('recruit46-' + suffix)


def count(rows, field):
    return sum(int(row[field]) > 0 for row in rows)


def key(row):
    return row['game'], row.get('site', row.get('tile'))


def host(row):
    return row['game'], row['country']


def flag(row, *fields):
    return tuple(int(row[name]) for name in fields)


def limits():
    def ends(source):
        return {r['game']: r['terminal_sha256'] for r in read(source)
                if r['save_condition'] == 'battle_round_limit_exceeded'
                and flag(r, 'final_round', 'round_limit') == (1000, 999)}

    early, late = ends('limit32-games'), ends('soak42-games')
    assert len(early) == 9 and len(late) == 14 and early.keys().isdisjoint(late)
    final = [r for r in read('soak42-late') if flag(r, 'surviving', 'end_units') == (1, 0)]
    assert len(final) == len(set(map(host, final))) == 62 and count(final, 'vacant_army') == 56
    assert {r['game'] for r in final} == early.keys() | late.keys()
    new = [r for r in final if r['game'] in late]
    assert len(new) == 34 and count(new, 'vacant_army') == 29
    old = read('limit32-towns')
    assert len(old) == len(set(map(key, old))) == 52
    assert set(map(host, old)) == {host(r) for r in final if r['game'] in early}
    assert [count(old, k) for k in ('legal', 'if_vacant', 'if_pop270', 'if_both')] == [0, 11, 0, 50]
    assert all(int(r['guest']) >= 0 for r in old)
    prior = read('limit33-relief')
    assert len(prior) == 48 and len(set(map(key, prior))) == 6
    assert Counter(r['captor_between_if_order_repeats'] for r in read('limit33-order')) == {'-': 4, '0': 1, '1': 1}
    hosts, sites = table('hosts'), table('sites')
    assert len(hosts) == 34 and set(map(host, hosts)) == set(map(host, new))
    assert len(sites) == len(set(map(key, sites))) == 101
    assert Counter(map(host, sites)) == {host(r): int(r['sites']) for r in hosts}
    assert Counter(r['type'] for r in sites) == {'0': 85, '1': 8, '2': 2, '3': 6}
    assert len({(r['game'], r['seat']) for r in old + sites if int(r['if_vacant'])}) == 23
    assert all(flag(r, 'place', 'legal', 'recovery_target', 'if_pop270') == (0, 0, -1, 0) for r in sites)
    assert [count(sites, k) for k in ('if_vacant', 'if_both', 'if_vacant_repaired', 'if_all')] == [31, 99, 32, 101]
    assert sum(int(r['if_both']) > 0 and r['if_vacant'] == '0' for r in sites) == 68
    guests = [r for r in sites if r['guest'] != '-1']
    assert len(guests) == 100
    assert all(flag(r, 'guest_ai', 'guest_access', 'commands', 'capped') == (1, 1, 1, 0) for r in guests)
    vacant = [r for r in guests if int(r['if_vacant']) > 0]
    assert len(vacant) == 31 and all(r['tile'] == r['vacant_target'] for r in vacant)
    assert sum(r['guest_visible_stops'] == '0' for r in vacant) == 3
    possible = [r for r in vacant if int(r['guest_visible_stops']) > 0]
    assert {(r['tile'], r['delegated']) for r in possible if r['ai'] == '0'} == {('8304', '0'), ('6777', '0')}
    return late, {key(r): r for r in sites}, {key(r) for r in possible if r['ai'] == '1'}


def moves(sites, chosen, checks):
    trials, order = table('relief'), table('order')
    assert len(trials) == 112 and len(chosen) == len(order) == 26
    assert set(map(key, trials)) == set(map(key, order)) == chosen
    assert len({x['game'] for x in order}) == 8 and len({(x['game'], x['host']) for x in order}) == 12
    assert Counter(flag(t, 'card', 'money', 'industry', 'food') for t in trials) == {
        (0, 60, 0, 0): 49, (33, 100, 20, 0): 38, (25, 90, 40, 0): 23, (17, 100, 15, 0): 2}
    assert Counter(t['territory_changes'] for t in trials) == {'0': 79, '1': 33}
    groups = defaultdict(list)
    for t in trials:
        s = sites[key(t)]
        assert flag(t, 'move_status', 'ended') == (0, 0)
        assert t['host_unit_id'] != t['visitor_id'] and t['stop'] != t['site']
        assert flag(t, 'host', 'guest', 'visitor_id', 'card', 'guard', 'threat') == flag(
            s, 'seat', 'guest', 'guest_unit', 'vacant_card', 'guard', 'threat')
        groups[key(t)].append(t)
    timing, cases = Counter(), Counter()
    for row in order:
        s, branches = sites[key(row)], groups[key(row)]
        assert checks[key(row)] == {'in_scope': int(s['adjacent_hostiles']), 'out_of_scope': 0}
        assert row['host'] == s['country'] and row['visitor_id'] == s['guest_unit']
        assert flag(row, 'guard', 'threat') == flag(s, 'guard', 'threat')
        assert len(branches) == len({t['stop'] for t in branches}) == int(s['guest_visible_stops']) == int(row['stops'])
        assert count(branches, 'territory_changes') == int(row['changes_territory'])
        signatures, = {t['captors_seat_at_source'] for t in branches}
        h, g = flag(row, 'host_first', 'guest_first')
        assert h != g
        risk = '-'
        if signatures == '-':
            assert row['neighbor'] == row['neighbor_first'] == '-'
        else:
            stamps = [int(v) for v in row['neighbor_first'].split(',')]
            assert len(stamps) == len(row['neighbor'].split(',')) == len({v.split('@')[0] for v in signatures.split(',')})
            assert all(t not in (h, g) for t in stamps)
            risk = str(int(any((g < t < h) if g < h else (t > g or t < h) for t in stamps)))
        assert row['between_if_repeat'] == risk
        timing[risk] += 1
        cases[risk] += len(branches)
    assert timing == {'-': 14, '0': 8, '1': 4} and cases == {'-': 70, '0': 33, '1': 9}
    assert count(order, 'guard') == 8 and count(order, 'threat') == 12
    assert {x['site'] for x in order if x['between_if_repeat'] == '1' and x['guard'] == '0'} == {'7023'}
    return {r['game'] for r in order}


def other(sites, checks):
    fixes = table('repair')
    assert len(fixes) == 2 and set(map(key, fixes)) == {k for k, s in sites.items() if int(s['durability']) < 30}
    bare, = [s for s in sites.values() if s['guest'] == '-1']
    free, = [r for r in fixes if key(r) == key(bare)]
    full, = [r for r in fixes if key(r) != key(bare)]
    for fix in fixes:
        assert flag(fix, 'durability', 'pop', 'host', 'guest') == flag(
            sites[key(fix)], 'durability', 'population', 'seat', 'guest')
        assert flag(fix, 'cards', 'repair_proposal', 'legal_repair', 'paid_repair') == (0, -1, 1, 1)
        assert int(fix['durability_after']) == int(fix['durability']) + 35
    assert flag(free, 'durability', 'repair_money', 'repair_industry', 'cards_after', 'recovery_after',
                'card', 'money', 'industry', 'strength', 'move', 'blocked') == (27, 85, 51, 16, 28223, 0, 60, 0, 60, 0, 1)
    assert flag(full, 'durability', 'pop', 'cards_after', 'recovery_after') == (12, 50, 0, -1)
    assert checks[key(free)] == {'visible_friendly': 0, 'visible_hostile': 2080}
    assert checks[key(full)] == {'visible_friendly': 0, 'visible_hostile': 1032}
    poor, = [r for r in sites.values() if r['all_target'] == '-1']
    assert flag(poor, 'if_all', 'tile', 'ai', 'delegated') == (7, 6149, 0, 0)
    assert checks[key(poor)] == {'food': 0, 'country_income_food': 0, 'choices': 7,
                                 'least_consumption': 4, 'one_short_target': -1, 'enough_target': 6149}
    contacts = table('neighbors')
    assert len(contacts) == 10 and all(key(c) == key(free) for c in contacts)
    units = defaultdict(set)
    for c in contacts:
        taken = int(c['occupied'])
        assert flag(c, 'country', 'visible', 'offered', 'applied', 'before', 'loss') == (
            25, 1, taken, taken, taken * 60, taken * 20)
        units[(c['source'], c['unit'])].add(taken)
    assert len(units) == 5 and all(flags == {0, 1} for flags in units.values())
    command, *hits = table('history')
    assert all(r['game'] == free['game'] and r['target'] == free['tile'] and r['round'] == '966'
               for r in [command] + hits)
    assert flag(command, 'seat', 'step', 'kind', 'card', 'delegated', 'sector') == (0, 1286819, 4, 0, 1, 11)
    strength = 60
    assert len(hits) == 4 and len({r['actor'] for r in hits}) == 4
    assert {r['country'] for r in hits} == {'egy'} and command['country'] == 'fra'
    assert [int(r['victim_loss']) for r in hits] == [15, 20, 10, 15]
    for hit in hits:
        assert flag(hit, 'seat', 'defender', 'victim', 'applied', 'victim_hp') == (25, 0, 3504, 1, strength)
        strength -= int(hit['victim_loss'])
    assert strength == 0 and sum(int(h['actor_loss']) for h in hits) == 5
    return free['game']


def hashes(late, ordered, siege, run):
    files = {(g, 'final.ew4save'): sha for g, sha in late.items()}
    for name, games, sources in [
        ('sources', ordered, ('rounds', 'country-turns', 'commands', 'exchanges')),
        ('history-sources', [siege], ('rounds', 'cities', 'unit-lineage', 'commands', 'exchanges'))
    ]:
        rows = table(name)
        expected = {(g, s + '.tsv') for g in games for s in sources}
        assert len(rows) == len(expected) and {(r['game'], r['file']) for r in rows} == expected
        files.update({(r['game'], r['file']): r['sha256'] for r in rows})
    assert len(files) == 51
    for (game, file), digest in files.items():
        assert len(digest) == 64 and bytes.fromhex(digest)
        if run:
            with (run/game/file).open('rb') as src:
                assert hashlib.file_digest(src, 'sha256').hexdigest() == digest, (game, file)
    print('Original SHA-256:', '51 matched' if run else '51 recorded (no source directory supplied)')


if __name__ == '__main__':
    if not __debug__ or len(sys.argv) > 2:
        raise SystemExit('Run without -O. Optional argument: original run directory.')
    ends, locations, included = limits()
    observations = defaultdict(dict)
    for item in table('constraints'):
        assert item['metric'] not in observations[key(item)]
        observations[key(item)][item['metric']] = int(item['value'])
    assert len(observations) == 29
    games = moves(locations, included, observations)
    france = other(locations, observations)
    hashes(ends, games, france, Path(sys.argv[1]) if len(sys.argv) == 2 else None)
    print('23 limit ends (9 + 14), 62 surviving seats without units, 153 facilities.')
    print('Later cohort: 101 facilities, 31 after vacancy, 26 AI sites, 112 independent branches.')
    print('Order if repeated: 14 no adjacent captor, 8 host first, 4 possible interruption.')
    print('Two repair tests and one food threshold checked separately from 4 recorded hits.')
