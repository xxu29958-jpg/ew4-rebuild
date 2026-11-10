"""Export natural original movement observations, without original code/assets."""
import argparse
import hashlib
import json
from pathlib import Path

BASE = 'd8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288'


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_observation(path):
    messages = [json.loads(line)['message'] for line in path.read_text(encoding='utf-8').splitlines()]
    require(messages[0].get('kind') == 'provenance' and messages[0]['baseSha256'] == BASE, 'Wrong original APK')
    require(not any(row.get('type') == 'error' for row in messages), 'Observer failed')
    rows = [row['payload'] for row in messages if row.get('payload', {}).get('kind') != 'ready' and 'payload' in row]
    require([row['sequence'] for row in rows] == list(range(len(rows))), 'Missing/reordered observation')
    require(rows[0]['kind'] == 'start' and rows[-1]['kind'] == 'stop', 'Incomplete observation')
    def one(kind):
        selected = [row for row in rows if row['kind'] == kind]
        require(len(selected) == 1, 'Expected one ' + kind)
        return selected[0]
    move = one('move-enter')
    started = one('move-started')
    arrival = one('arrival-leave')
    require(move['instant'] == 0, 'Not a natural animated move')
    require(started['callId'] == move['callId'], 'Wrong movement pairing')
    require(len(started['path']) >= 2 and started['path'][0] == move['source']
            and started['path'][-1] == move['target'], 'Invalid native path')
    before, after = move['state'], rows[-1]['state']
    require(arrival['state']['tiles'] == after['tiles'], 'State changed after arrival')
    require(before['rng'] == after['rng'] and not any(row['kind'] == 'rng' for row in rows), 'Unexpected random effect')
    claims = {row['callId']: row for row in rows if row['kind'] == 'claim-enter'}
    changes = []
    for row in rows:
        if row['kind'] == 'claim-leave':
            initial = claims.pop(row['callId'])['tile']
            final = row['tile']
            require(initial['id'] == final['id'], 'Claim pairing changed tile')
            if initial['country'] != final['country']:
                changes.append((initial['id'], initial['country'], final['country']))
    require(not claims, 'Incomplete claim')
    changed_tiles = {old['id'] for old, new in zip(before['tiles'], after['tiles']) if old['country'] != new['country']}
    require(changed_tiles == {change[0] for change in changes}, 'Unclassified ownership writer')
    return move, started['path'], before, after, changes


def write_state(lines, state):
    countries = state['countries']
    require([row['id'] for row in countries] == list(range(5)), 'Missing frozen countries')
    lines.append('COUNTRIES 5')
    for country in countries:
        words = country['words']
        owned = country['owned']
        require(len(set(owned)) == len(owned), 'Duplicate territory')
        lines.append('COUNTRY ' + ' '.join(map(str, [country['id'], words[0], country['flags'][0],
                                                     words[10] & 0xffffffff, words[11], len(owned), *owned])))
    tiles = state['tiles']
    require(len(tiles) == 441 and len({tile['id'] for tile in tiles}) == 441, 'Missing/duplicate active tiles')
    lines.append('TILES 441')
    for tile in tiles:
        require(tile['active'] == 1, 'Inactive tile in active snapshot')
        building = tile['construction']
        fields = [tile['id'], tile['country'], tile['terrain'], tile['fire'], tile['objective'], tile['trigger'],
                  building[0] if building else -1, building[1] if building else 0, int(tile['unit'] is not None)]
        unit = tile['unit']
        if unit:
            require(unit['country'] == tile['country'], 'Independent unit allegiance requires classification')
            words, flags = unit['words'], unit['flags']
            fields.extend(unit['definition'][:3])
            fields.extend(words[index] for index in [0, 1, 2, 5, 6, 7, 8, 9, 10, 11, 16])
            fields.extend(flags[index] for index in [1, 2, 3])
            fields.extend(words[index] for index in [17, 18, 19])
            fields.append(unit['general']['id'] if unit['general'] else -1)
            require(len(words) == 21, 'Missing native death-event field')
            fields.append(words[20])
        lines.append('TILE ' + ' '.join(map(str, fields)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('observations', nargs='+', type=Path)
    args = parser.parse_args()
    require(len(args.observations) == 2, 'Expected the two qualified natural moves')
    samples = [read_observation(path) for path in args.observations]
    require(samples[0][3]['tiles'] == samples[1][2]['tiles'], 'Natural moves do not form one continuous state chain')
    lines = ['EW4-MOVEMENT-ACTION 2', 'BASE ' + BASE, 'MOVES 2']
    for path, (move, route, before, after, changes) in zip(args.observations, samples):
        lines.extend(['SOURCE ' + hashlib.sha256(path.read_bytes()).hexdigest(), 'BEFORE'])
        write_state(lines, before)
        lines.append(f"COMMAND {move['source']} {move['target']}")
        lines.append('PATH ' + ' '.join(map(str, [len(route), *route])))
        lines.append('CHANGES ' + str(len(changes)))
        lines.extend('CHANGE ' + ' '.join(map(str, change)) for change in changes)
        lines.append('AFTER')
        write_state(lines, after)
    lines.append('END')
    with args.output.open('x', encoding='utf-8', newline='\n') as output:
        output.write('\n'.join(lines) + '\n')
    print('Two continuous natural moves exported with 882 before/after tile comparisons per side')


if __name__ == '__main__':
    main()
