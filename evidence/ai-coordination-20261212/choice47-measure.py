"""Collect non-instrumented sample costs and parity hashes from the four timed programs."""
import csv
import hashlib
import math
import subprocess
import sys
from pathlib import Path

p = Path(sys.argv[1])
directory = p / 'measured'
directory.mkdir()
out = p / 'export'
prior = list(csv.DictReader((out / 'choice47-trials.tsv').read_text().splitlines(), delimiter='\t'))
matrix = {(r['stage'], r['seq'], r['mode']): r for r in prior}
assert len(matrix) == 6768
arms = ['before', 'after']
data = []
summaries = []


def quantile(values, fraction):
    return sorted(values)[math.ceil(len(values) * fraction) - 1]


def emit(label, rows):
    with (out / ('choice47-' + label + '.tsv')).open('x', encoding='utf8', newline='') as file:
        wr = csv.DictWriter(file, rows[0].keys(), delimiter='\t', lineterminator='\n')
        wr.writeheader()
        wr.writerows(rows)


def measure(phase, flavor, batch, order, group):
    key = f'{phase}-{flavor}'
    f = directory / f'{key}-{group}-{batch}'
    args = [p / ('clock-' + key + '.exe'), group]
    proc = subprocess.run(args, check=False, capture_output=True, timeout=20)
    with f.with_suffix('.tsv').open('xb') as raw:
        raw.write(proc.stdout)
    with f.with_suffix('.txt').open('xb') as raw:
        raw.write(proc.stderr)
    proc.check_returncode()
    rows = list(csv.DictReader(proc.stdout.decode('ascii').splitlines(), delimiter='\t'))
    assert len(rows) == (312 if group == 'timing' else 3072)
    peak = int(proc.stderr.strip())
    base = []
    values = []
    for r in rows:
        cost = int(r.pop('ns'))
        k = r['stage'], r['seq'], str(arms.index(phase))
        obs = matrix[k]
        assert r['live'] == str(int(flavor == 'ON'))
        if flavor == 'ON':
            assert all(obs[name] == v for name, v in r.items() if name != 'live'), (k, r, obs)
        line = '\t'.join(r.values()) + '\n'
        base.append(line)
        values.append(cost)
        if group == 'timing' and flavor == 'ON':
            data.append(dict(batch=batch, order=order, arm=phase, stage=r['stage'], seq=r['seq'], ns=cost))
    digest = hashlib.sha256(''.join(base).encode('ascii')).hexdigest()
    summaries.append(dict(arm=phase, flag=flavor, group=group, batch=batch, order=order, samples=len(rows),
                          peak_working_bytes=peak, p50_ns=quantile(values, .50), p95_ns=quantile(values, .95),
                          max_ns=max(values), response_sha256=digest))
    return digest


for flavor in ('ON', 'OFF'):
    a, b = [measure(phase, flavor, 0, i, 'limits') for i, phase in enumerate(arms)]
    if flavor == 'OFF':
        assert a == b
a, b = [measure(phase, 'OFF', 0, i, 'timing') for i, phase in enumerate(arms)]
assert a == b
signatures = {}
for batch in range(1, 7):
    for order, phase in enumerate(arms if batch % 2 else reversed(arms)):
        h = measure(phase, 'ON', batch, order, 'timing')
        assert h == signatures.setdefault(phase, h)
emit('profiles', summaries)
emit('cost', data)
print('profiles', len(summaries), 'timed', len(data))
