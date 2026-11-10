"""Check that the movement observer's distinct native fields stay distinct."""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location(
    'movement_export', Path(__file__).resolve().parents[1] / 'tools/export_movement_actions.py')
exporter = importlib.util.module_from_spec(spec)
spec.loader.exec_module(exporter)


class MovementExportTest(unittest.TestCase):
    def test_cooldown_does_not_use_unit_objective(self):
        state = {
            'countries': [dict(id=i, words=[0] * 12, owned=[], flags=[0]) for i in range(5)],
            'tiles': [dict(id=i, country=0, terrain=0, fire=0, objective=0, trigger=-1,
                           active=1, construction=None, unit=None) for i in range(441)],
        }
        state['countries'][0]['owned'] = list(range(441))
        unit = dict(country=0, words=[0] * 20, flags=[0] * 4, definition=[0,0,0], general=None)
        state['tiles'][0]['unit'] = unit
        for objective, cooldown in [(1,3), (2,-1)]:
            with self.subTest(objective=objective, cooldown=cooldown):
                unit['words'][13] = objective  # native +0x54
                unit['words'][16] = cooldown   # native +0x60
                lines = []
                exporter.write_state(lines, state)
                tile = next(line for line in lines if line.startswith('TILE 0 '))
                self.assertEqual(int(tile.split()[23]), cooldown)


if __name__ == '__main__':
    unittest.main()
