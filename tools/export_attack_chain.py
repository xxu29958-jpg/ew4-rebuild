"""Extract complete natural attack observations; no calculated expected values."""
import argparse
import hashlib
import json
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def export(path):
    messages = [json.loads(line)['message'] for line in path.read_text(encoding='utf-8').splitlines()]
    require(messages[0].get('baseSha256') == 'd8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288',
            'Wrong original APK')
    require(not any(row.get('type') == 'error' for row in messages), 'Observer error')
    rows = [row['payload'] for row in messages if 'sequence' in row.get('payload', {})]
    require([row['sequence'] for row in rows] == list(range(len(rows))), 'Missing observation')
    require(rows[-1]['kind'] == 'stop', 'Incomplete recording')
    before = [r for r in rows if r['kind'] == 'battle-enter' and r['offset'] == '0x81820']
    after = [r for r in rows if r['kind'] == 'battle-leave' and r['offset'] == '0x81e70']
    require(len(before) == len(after) == 3, 'Expected three continuous natural attacks')
    lines = ['EW4-NATURAL-ATTACK 1', 'TRACE ' + hashlib.sha256(path.read_bytes()).hexdigest(), 'ATTACKS 3']

    def row(*values):
        lines.append(' '.join(map(str, values)))

    def state(record):
        countries = {}
        for tile in record['tiles']:
            country = tile['country']
            if country:
                name = country['name']
                require(name not in countries or countries[name] == country, 'Inconsistent country capture')
                countries[name] = country
        require(len(countries) == 5, 'Incomplete countries')
        row('COUNTRIES', len(countries))
        for name, country in sorted(countries.items()):
            require(name.isascii() and name.isalpha(), 'Invalid name token')
            row('COUNTRY', name, country['group'], country['flags'][0], country['flags'][3],
                country['flags'][37], *country['kills'])
        require(len(record['tiles']) == len({t['id'] for t in record['tiles']}) == 441, 'Incomplete active map')
        row('TILES', 441)
        for tile in record['tiles']:
            unit = tile['unit']
            building = tile['construction']
            # The historical observer mislabeled a duplicate building getter.
            # It did not capture installations; do not invent a missing value.
            require(tile['installationType'] == (building[0] if building else -1), 'Unexpected historical field meaning')
            values = ['TILE', tile['id'], tile['country']['name'] if tile['country'] else '-', tile['fire'],
                      building[0] if building else -1, building[1] if building else 0,
                      int(unit is not None)]
            if unit:
                require(unit['country'] == tile['country'], 'Conflicting unit owner')
                words, flags = unit['words'], unit['flags']
                values.extend(unit['definition'][:3])
                values.extend(words[i] for i in [0, 1, 2, 5, 6, 7, 8, 9, 10, 11, 16, 20])
                values.extend(flags[i] for i in [1, 2, 4])
                values.append(int(words[12] > 0))
                values.append(unit['general']['id'] if unit['general'] else -1)
            row(*values)

    for index, (start, end) in enumerate(zip(before, after)):
        require(start['exchange'] == end['exchange'] == index + 1, 'Wrong exchange pairing')
        require(start['sequence'] < end['sequence'], 'Inverted exchange')
        if index:
            require(start['rng'] == after[index - 1]['rng'], 'Unmodeled random call between attacks')
        row('BEFORE')
        state(start)
        row('COMMAND', *start['arguments'], int(start['rng'], 16))
        row('RESULT', end['state']['words'][5], end['state']['words'][4], end['state']['words'][7],
            end['state']['words'][8], int(end['rng'], 16))
        row('AFTER')
        state(end)
    row('END')
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    result = export(args.source)
    with args.output.open('x', encoding='utf-8', newline='\n') as stream:
        stream.write(result)
