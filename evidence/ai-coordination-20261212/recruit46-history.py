"""Extract the actual last actions at the sole unoccupied facility. No replay."""
import csv
import hashlib
from pathlib import Path
import sys


def rows(path):
    with path.open(encoding='utf-8-sig', newline='') as file:
        yield from csv.DictReader(file, delimiter='\t')


def digest(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()


def main(run, published, output):
    lone, = [s for s in rows(published/'recruit46-sites.tsv') if s['guest'] == '-1']
    game, site, host = (lone[k] for k in ('game', 'tile', 'seat'))
    path = run/game
    source, = [s for s in rows(published/'soak42-games.tsv') if s['game'] == game]
    assert digest(path/'final.ew4save') == source['terminal_sha256']
    last = []
    for r in rows(path/'commands.tsv'):
        if site not in (r['source'], r['target']):
            continue
        if r['seat'] == host and r['target'] == site and r['kind'] in ('4', 'card'):
            last.clear()
        last.append(r)
    assert last[0]['seat'] == host and len(last) == 5
    hits = {x['step']: x for x in rows(path/'exchanges.tsv') if x['target'] == site}
    victim, = {hits[x['step']]['victim'] for x in last[1:]}
    data, = [x for x in rows(path/'unit-lineage.tsv') if x['unit_identity'] == victim]
    assert data['country'] == host and int(data['battles_fought']) == len(last) - 1
    changes = [r for r in rows(path/'cities.tsv') if r['tile'] == site]
    assert changes[-1]['new_seat'] == host and int(changes[-1]['step']) < int(last[0]['step'])
    snapshots = {(x['round'], x['seat']): x for x in rows(path/'rounds.tsv')}
    after = snapshots[str(int(last[0]['round']) + 1), host]
    assert after['units_created'] == after['units_removed'] == '1'
    output.mkdir()
    with (output/'recruit46-history.tsv').open('x', encoding='utf8', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        command = 'step round seat kind source target card delegated sector'.split()
        damage = 'defender actor victim applied actor_hp victim_hp actor_loss victim_loss'.split()
        writer.writerow(['game', 'country', *command, *damage])
        for r in last:
            nation = snapshots[r['round'], r['seat']]['country']
            hit = hits.get(r['step'], {})
            if hit:
                assert all(hit[k] == r[k] for k in ('seat', 'round', 'source', 'target'))
                assert hit['applied'] == '1' and hit['defender'] == host
            writer.writerow([game, nation, *(r[k] for k in command), *(hit.get(k, '-') for k in damage)])
    with (output/'recruit46-history-sources.tsv').open('x', encoding='utf8', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(['game', 'file', 'sha256'])
        for name in ('rounds', 'unit-lineage', 'cities', 'commands', 'exchanges'):
            writer.writerow([game, name+'.tsv', digest(path/(name+'.tsv'))])


if __name__ == '__main__':
    main(*map(Path, sys.argv[1:]))
