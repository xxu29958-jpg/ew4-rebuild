from pathlib import PureWindowsPath


ORIGINAL_UNLISTED_SCENARIOS = ('campaign1_02b.btl', 'tutorials1.btl', 'tutorials2.btl')


def classic_scenario_paths(assets, entries):
    scenario_names = set(ORIGINAL_UNLISTED_SCENARIOS)
    for entry in entries.values():
        for attribute in ('file', 'file2'):
            name = entry.get(attribute)
            if not name:
                continue
            path = PureWindowsPath(name)
            if path.name != name or path.drive or path.suffix != '.btl':
                raise ValueError(f'Invalid original scenario filename in {attribute}: {name!r}')
            scenario_names.add(name)

    paths = [assets / name for name in sorted(scenario_names)]
    for path in paths:
        if not path.is_file():
            raise FileNotFoundError(f'Original scenario file is missing: {path}')
    return paths
