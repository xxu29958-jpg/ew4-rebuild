"""Join the extra release probes to existing last-round country order and command records.

Run with the original run directory, published evidence directory, and a new
output directory. Never advance a country turn or edit the input saves.
"""
import csv
import hashlib
from collections import defaultdict
from pathlib import Path
import sys


def read(path):
    with path.open(encoding='utf-8-sig', newline='') as src:
        yield from csv.DictReader(src, delimiter='\t')


def unique(values):
    value, = set(values)
    return value


def fingerprint(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def between(first, intervening, last):
    if first < last:
        return first < intervening < last
    return intervening > first or intervening < last


def summarize(path, sites):
    checkpoints = [r for r in read(path/'country-turns.tsv') if r['round'] == '999']
    order = {x['country']: int(x['first_step']) for x in checkpoints}
    assert len(order) == len(checkpoints)
    assert all(a['next_step'] == b['first_step'] for a, b in zip(checkpoints, checkpoints[1:]))
    last_armed = defaultdict(int)
    last_visit, last_exit, attack, same_actor = {}, {}, {}, {}
    countries = {}
    last_round = {}
    for r in read(path/'rounds.tsv'):
        seat = r['seat']
        countries[seat] = r['country']
        if int(r['units']) > 0:
            last_armed[seat] = max(last_armed[seat], int(r['round']))
        if r['round'] == '1000':
            last_round[seat] = int(r['units'])
    for r in read(path/'exchanges.tsv'):
        site = r['source']
        if r['applied'] == '1' and site in sites and sites[site][0]['guest'] == r['seat']:
            attack[site] = int(r['round'])
            if sites[site][0]['visitor_id'] == r['actor']:
                same_actor[site] = int(r['round'])
    with (path/'commands.tsv').open('rb') as f:
        assert next(f).split(b'\t')[:6] == [b'step', b'round', b'seat', b'kind', b'source', b'target']
        for row in f:
            _, rnd, seat, kind, start, end, _ = row.split(b'\t', 6)
            if kind not in (b'1', b'move') or start == end:
                continue
            a, b = start.decode(), end.decode()
            if a in sites and seat.decode() == sites[a][0]['guest']:
                last_exit[a] = int(rnd)
            if b in sites and seat.decode() == sites[b][0]['guest']:
                last_visit[b] = int(rnd)
    for site, trials in sites.items():
        first = trials[0]
        host, guest = first['host'], first['guest']
        assert last_round[host] == 0
        assert len(trials) == len({t['stop'] for t in trials})
        h, g = order[host], order[guest]
        signatures = {t['captors_seat_at_source'] for t in trials}
        assert len(signatures) == 1
        rivals = {x.split('@')[0] for x in signatures.pop().split(',') if x != '-'}
        assert not rivals.intersection({host, guest})
        timing = [(s, order[s], between(g, order[s], h)) for s in sorted(rivals, key=int)]
        yield [path.name, site, countries[host], countries[guest], first['visitor_id'],
               last_armed[host] + 1, last_visit.get(site, '-'), last_exit.get(site, '-'),
               attack.get(site, '-'), same_actor.get(site, '-'), h, g,
               ','.join(countries[s] for s, _, _ in timing) or '-',
               ','.join(str(t) for _, t, _ in timing) or '-',
               int(any(x for _, _, x in timing)) if timing else '-',
               len(trials), sum(int(t['territory_changes']) > 0 for t in trials),
               unique(t['guard'] for t in trials), unique(t['threat'] for t in trials)]


def main(run, published, output):
    output.mkdir()
    expected = {t['game']: t['terminal_sha256'] for t in read(published/'soak42-games.tsv')
                if t['save_condition'] == 'battle_round_limit_exceeded'}
    groups = defaultdict(lambda: defaultdict(list))
    for t in read(published/'recruit46-relief.tsv'):
        assert t['move_status'] == t['ended'] == '0' and t['host_unit_id'] != t['visitor_id']
        groups[t['game']][t['site']].append(t)
    assert sum(len(d) for d in groups.values()) == 26
    with (output/'recruit46-order.tsv').open('x', encoding='utf8', newline='') as dest, \
            (output/'recruit46-sources.tsv').open('x', encoding='utf8', newline='') as provenance:
        writer = csv.writer(dest, delimiter='\t', lineterminator='\n')
        writer.writerow(('game site host guest visitor_id no_army_since last_guest_move_in last_guest_move_out '
                         'last_guest_attack last_visitor_attack host_first guest_first '
                         'neighbor neighbor_first between_if_repeat stops changes_territory guard threat').split())
        hashes = csv.writer(provenance, delimiter='\t', lineterminator='\n')
        hashes.writerow(['game', 'file', 'sha256'])
        for game, sites in groups.items():
            path = run/game
            assert fingerprint(path/'final.ew4save') == expected[game]
            writer.writerows(summarize(path, sites))
            for filename in ('rounds.tsv', 'country-turns.tsv', 'commands.tsv', 'exchanges.tsv'):
                hashes.writerow([game, filename, fingerprint(path/filename)])


if __name__ == '__main__':
    main(*map(Path, sys.argv[1:]))
