"""Export a private read-only original movement observation for C++ replay."""
import argparse
import json
from pathlib import Path

BASE = 'd8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288'

def export(path):
    data = json.loads(path.read_text(encoding='utf-8'))
    if data.get('baseSha256') != BASE:
        raise ValueError('Wrong original APK')
    if any(record.get('type') == 'error' for record in data['records']):
        raise ValueError('Observer contains errors')
    observations = [record['payload'] for record in data['records'] if record.get('payload', {}).get('kind') == 'movement']
    if len(observations) != 1:
        raise ValueError('Expected exactly one complete observation')
    observation = observations[0]
    if observation.get('unchanged') is not True:
        raise ValueError('Missing unchanged-state verification')
    width, height = observation['width'], observation['height']
    tiles = observation['tiles']
    if width != 79 or height != 68 or len(tiles) != width * height:
        raise ValueError('Wrong/incomplete original world')
    sources = []
    for tile_id, tile in enumerate(tiles):
        if len(tile) not in (10, 13) or tile[9] not in (0, 1) or len(tile) != 10 + 3 * tile[9]:
            raise ValueError(f'Invalid tile observation {tile_id}')
        if tile[9]:
            sources.append(tile_id)
    queries = observation['queries']
    if [query['source'] for query in queries] != sources:
        raise ValueError('Missing/duplicate/reordered unit queries')
    selected = next((query for query in queries if query['source'] == observation['natural']['source']), None)
    if selected is None or selected['destinations'] != observation['natural']['destinations']:
        raise ValueError('Natural UI targets differ')
    lines = ['EW4-MOVEMENT-NATURAL 1', f'BASE {BASE}', f'WORLD {width} {height} {observation["active"]}', f'TILES {len(tiles)}']
    lines += [' '.join(map(str, tile)) for tile in tiles]
    lines.append(f'QUERIES {len(queries)}')
    for query in queries:
        nodes = query['nodes']
        if not nodes or len(nodes) > 4000 or any(len(node) != 4 for node in nodes):
            raise ValueError('Invalid native nodes')
        if [pair[0] for pair in query['paths']] != query['destinations']:
            raise ValueError('Missing/duplicate native paths')
        lines += [f'SOURCE {query["source"]}', f'NODES {len(nodes)}']
        lines += [' '.join(map(str, node)) for node in nodes]
        lines.append('DESTINATIONS ' + str(len(query['destinations'])) + ' ' + ' '.join(map(str, query['destinations'])))
        lines.append(f'PATHS {len(query["paths"])}')
        for target, path_ids in query['paths']:
            if not path_ids or path_ids[0] != query['source'] or path_ids[-1] != target:
                raise ValueError('Invalid native path endpoints')
            lines.append(' '.join(map(str, [target, len(path_ids), *path_ids])))
    lines.append('END')
    return '\n'.join(lines) + '\n'

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('input', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    result = export(args.input)
    with args.output.open('x', encoding='utf-8', newline='\n') as stream:
        stream.write(result)
