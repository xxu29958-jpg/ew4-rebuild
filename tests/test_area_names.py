"""Map-name compilation contracts; fixtures use literal world tile IDs."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from presentation_assets import battle_area_names, read_area_names


def battle(records):
    # A 2x3 battle rectangle does not renumber tiles in the 5372-cell world.
    header = [2, 1, 13, 30, 2, 3, 1, len(records), 0, 0, 0, 0, 22, 8, 0, 24, 0, 0]
    data = bytearray(struct.pack('<18i', *header) + bytes(180 + 6))
    for tile, name in records:
        data.extend(struct.pack('<2h12B', tile, name, 0, 1, 0, 2, 255, 255, 0, 0, 0, 0, 0, 0))
    return data


class AreaNamesTest(unittest.TestCase):
    def test_world_indices_absence_and_original_spelling(self):
        actual = battle_area_names(battle([(2783, 12), (2403, -1), (2784, 77)]),
                                   {12: 'BORDEAUX', 77: 'NEW YORK'}, 5372, 'literal.btl')
        self.assertEqual(actual, {'2783': 'BORDEAUX', '2784': 'NEW YORK'})

    def test_bad_references_fail_with_location(self):
        for records, message in [([(2783, 99)], 'tile 2783, name 99'),
                                 ([(2783, 12), (2783, -1)], 'tile: literal.btl: 2783'),
                                 ([(5372, 12)], 'tile: literal.btl: 5372')]:
            with self.subTest(records=records), self.assertRaisesRegex(ValueError, message):
                battle_area_names(battle(records), {12: 'BORDEAUX'}, 5372, 'literal.btl')

    def test_truncated_section_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'section: truncated.btl'):
            battle_area_names(battle([(2783, 12)])[:-1], {12: 'BORDEAUX'}, 5372, 'truncated.btl')

    def test_name_source_rejects_duplicate_and_empty(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'names.xml'
            source.write_text('<names><name id="12" name="BORDEAUX"/></names>', encoding='utf8')
            self.assertEqual(read_area_names(source), {12: 'BORDEAUX'})
            for records in ['<name id="12" name="A"/><name id="12" name="B"/>',
                            '<name id="12" name=" "/>']:
                source.write_text('<names>' + records + '</names>', encoding='utf8')
                with self.assertRaisesRegex(ValueError, 'names.xml: 12'):
                    read_area_names(source)


if __name__ == '__main__':
    unittest.main()
