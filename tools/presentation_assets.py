"""Compile frozen presentation data, separately from authoritative rule identities.

PVR maps use uncompressed RGBA4444. BILE's serialized pointers are discarded;
only bounded indices, transforms and animation keyframes reach the renderer.
No original executable code is loaded by this compiler or the application.
"""
from pathlib import Path
import hashlib
import json
import math
import shutil
import struct
import xml.etree.ElementTree as ET
import zlib

ARMY_NAMES = [
    "Militia", "Line Infantry", "Light Infantry", "Grenadier", "Guards", "Machine Gun",
    "Light Cavalry", "Heavy Cavalry", "Guards Cavalry", "Armored Car", "Light Artillery",
    "Heavy Artillery", "Siege Artillery", "Rocket", "Privateer", "Frigate", "Battleship",
    "Ironclad", "Small Fortress", "Fortress", "Large Fortress", "Coastal Fort",
]


def pvr_image(path):
    data = path.read_bytes()
    header = struct.unpack_from('<13I', data)
    if (header[0], header[4], header[6:12]) != (52, 32784, (16, 61440, 3840, 240, 15, 559044176)):
        raise ValueError(f'Unsupported PVR encoding: {path.name}')
    height, width = header[1:3]
    if len(data) != 52 + width * height * 2:
        raise ValueError(f'Invalid PVR length: {path.name}')
    pixels = bytearray(width * height * 4)
    for i, (value,) in enumerate(struct.iter_unpack('<H', data[52:])):
        pixels[i*4:i*4+4] = bytes(((value >> 12) * 17, ((value >> 8) & 15) * 17,
                                  ((value >> 4) & 15) * 17, (value & 15) * 17))
    return width, height, bytes(pixels)


def write_png(path, image):
    """Lossless RGBA export using only the standard library; no build dependency."""
    width, height, pixels = image
    stride = width * 4
    rows = b''.join(b'\0' + pixels[y*stride:(y+1)*stride] for y in range(height))

    def chunk(kind, payload):
        return (struct.pack('>I', len(payload)) + kind + payload +
                struct.pack('>I', zlib.crc32(kind + payload)))

    path.write_bytes(b'\x89PNG\r\n\x1a\n' +
                     chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 6, 0, 0, 0)) +
                     chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def atlas(source, name):
    root = ET.fromstring('<root>' + (source / (name + '.xml')).read_text(encoding='utf-8-sig') + '</root>')
    return {e.attrib['name']: [float(e.attrib.get(k, 0)) if k.startswith('ref') else int(e.attrib.get(k, 0))
                              for k in ('x', 'y', 'w', 'h', 'refx', 'refy')]
            for e in root.find('Images')}


def animation(path):
    data = path.read_bytes()
    if data[:4] != b'BILE' or struct.unpack_from('<I', data, 4)[0] != 3:
        raise ValueError(f'Unsupported animation: {path.name}')
    start, count, fps = struct.unpack_from('<HHf', data, 12)
    blocks = {}
    for _ in range(count):
        tag, size, records = struct.unpack_from('<4sII', data, start)
        header_size = 12 if tag == b'BRTS' else 16
        blocks[tag] = (records, data[start+header_size:start+size])
        start += size
    if start != len(data):
        raise ValueError(f'Animation trailing data: {path.name}')
    formats = {b'BELE': '<7f2i8x', b'BXDI': '<2i', b'BMRF': '<HH4x', b'BYAL': '<i4x', b'BMTI': '<14I'}
    decoded = {}
    for tag, fmt in formats.items():
        count, raw = blocks[tag]
        decoded[tag] = list(struct.iter_unpack(fmt, raw))
        if len(decoded[tag]) != count:
            raise ValueError(f'Animation block count: {path.name} {tag!r}')
    strings = blocks[b'BRTS'][1]
    items = []
    layer_index = frame_index = index_index = 0
    for row in decoded[b'BMTI']:
        name = strings[row[1]:strings.index(b'\0', row[1])].decode('utf-8')
        anchor = struct.unpack('<2f', struct.pack('<2I', *row[2:4]))
        layers = []
        for _ in range(row[8]):
            frames = []
            for _ in range(decoded[b'BYAL'][layer_index][0]):
                key, size = decoded[b'BMRF'][frame_index]
                indices = decoded[b'BXDI'][index_index:index_index+size]
                if len(indices) != size or any(e < 0 or e >= len(decoded[b'BELE']) or
                                              i < -1 or i >= len(decoded[b'BMTI']) for e, i in indices):
                    raise ValueError(f'Invalid animation index: {path.name} {name}')
                frames.append([key, indices])
                index_index += size
                frame_index += 1
            layers.append(frames)
            layer_index += 1
        items.append([name, *anchor, row[6], row[7], layers])
    if (layer_index, frame_index, index_index) != tuple(len(decoded[tag]) for tag in (b'BYAL', b'BMRF', b'BXDI')):
        raise ValueError(f'Animation streams not consumed: {path.name}')
    return {'fps': fps, 'elements': decoded[b'BELE'], 'items': items}


def read_area_names(path):
    names = {}
    for entry in ET.parse(path).getroot():
        identity = int(entry.attrib['id'])
        name = entry.attrib['name']
        if identity < 0 or identity in names or not name.strip():
            raise ValueError(f'Invalid or duplicate area name: {path.name}: {identity}')
        names[identity] = name
    return names


def battle_area_names(data, names, world_tile_count, filename):
    header = struct.unpack_from('<18i', data)
    width, height, countries, overlays = header[4:8]
    start = 72 + countries * 180 + width * height
    if min(width, height) <= 0 or min(countries, overlays) < 0 or start + overlays * 16 > len(data):
        raise ValueError(f'Invalid battle area-name section: {filename}')
    result = {}
    seen_tiles = set()
    for index in range(overlays):
        tile, identity = struct.unpack_from('<2h', data, start + index * 16)
        if tile < 0 or tile >= world_tile_count or tile in seen_tiles:
            raise ValueError(f'Invalid or repeated area-name tile: {filename}: {tile}')
        seen_tiles.add(tile)
        if identity < 0:
            continue
        if identity not in names:
            raise ValueError(f'Missing area name: {filename}: tile {tile}, name {identity}')
        result[str(tile)] = names[identity]
    return result


def stage_presentation(source, target, additional_visuals=None):
    target.mkdir(exist_ok=False)
    inputs = {}

    def record(path):
        inputs[str(path.relative_to(source)).replace('\\', '/')] = hashlib.sha256(path.read_bytes()).hexdigest()

    def copy(name):
        record(source / name)
        shutil.copyfile(source / name, target / name)

    print_plate = Path(__file__).resolve().parents[1]/"artwork/campaign_print.jpg"
    shutil.copyfile(print_plate,target/"campaign-print.jpg")
    inputs["project/artwork/campaign_print.jpg"] = hashlib.sha256(print_plate.read_bytes()).hexdigest()
    field_art = Path(__file__).resolve().parents[1]/"artwork/field/plates.png"
    shutil.copyfile(field_art,target/"field-plates.png")
    inputs["project/artwork/field/plates.png"] = hashlib.sha256(field_art.read_bytes()).hexdigest()
    terrain_plate = Path(__file__).resolve().parents[1]/"assets_global/cartography_materials.jpg"
    shutil.copyfile(terrain_plate,target/"map-print.jpg")
    inputs["project/assets_global/cartography_materials.jpg"] = hashlib.sha256(terrain_plate.read_bytes()).hexdigest()
    front = print_plate.with_name("frontispiece.jpg")
    shutil.copyfile(front,target/"frontispiece.jpg")
    inputs["project/artwork/frontispiece.jpg"] = hashlib.sha256(front.read_bytes()).hexdigest()
    metadata = {'settlementArt': {}, 'armyNames': ARMY_NAMES, 'atlases': {}, 'motions': {}, 'maps': {}, 'buildingStyles': {},
                'areaNames': {}, 'countryColors': {}, 'countryFlags': {}, 'fonts': {}, 'textures': {}}
    world_tile_counts = {}
    # Preserve 64-pixel source cells and their 1-pixel filtering gutter.
    # The displayed interior is 62 pixels; IDs select a 4x4 atlas, row-major.
    for map_id, world in ((1, 'europe'), (2, 'america')):
        map_path = source / f'map{map_id}.bin'
        record(map_path)
        data = map_path.read_bytes()
        width, height = struct.unpack_from('<2i', data)
        columns, rows = (width+61)//62, (height+61)//62
        indices = [v[0] for v in struct.iter_unpack('<i', data[8:])]
        if len(indices) != columns * rows:
            raise ValueError('Map cell count does not match dimensions')
        for number in sorted({i//16+1 for i in indices if i >= 0}):
            name = f'map{map_id}_{number}'
            path = source / 'map' / (name + '.pvr')
            record(path)
            write_png(target / (name + '.png'), pvr_image(path))
        world_path = source / (world + '.bin')
        record(world_path)
        world_data = world_path.read_bytes()
        _, _, grid_width, grid_height = struct.unpack_from('<4i', world_data)
        cells = [list(world_data[i:i+9])+[0] for i in range(16, len(world_data), 12)]
        if len(cells) != grid_width * grid_height:
            raise ValueError('World visual cell count mismatch')
        world_tile_counts[map_id] = len(cells)
        metadata['maps'][str(grid_width)] = {'id': map_id, 'width': width, 'height': height,
                                           'columns': columns, 'indices': indices, 'cells': cells}
    record(source / 'def_areaname.xml')
    area_names = read_area_names(source / 'def_areaname.xml')
    for path in sorted(source.glob('*.btl')):
        record(path)
        data = path.read_bytes()
        header = struct.unpack_from('<18i', data)
        start = 72 + header[6] * 180 + header[4] * header[5]
        metadata['areaNames'][path.name] = battle_area_names(
            data, area_names, world_tile_counts[header[1]], path.name)
        bridges = {}
        for i in range(header[7]):
            entry = data[start+i*16:start+(i+1)*16]
            bridge = entry[12] | entry[13] | entry[14]
            if bridge: bridges[str(struct.unpack_from("<h",entry)[0])] = bridge
        metadata.setdefault("scenarioBridges", {})[path.name] = bridges
        metadata['buildingStyles'][path.name] = {
            str(struct.unpack_from('<h', data, start + i*16)[0]): data[start + i*16+7]
            for i in range(header[7]) if data[start + i*16+4] != 255}
        metadata['countryColors'][path.name] = [list(data[72+i*180+64:72+i*180+68]) for i in range(header[6])]
        metadata['countryFlags'][path.name] = [data[72+i*180+24:72+i*180+40].split(b'\0')[0].decode('ascii')
                                               for i in range(header[6])]
    record(source / 'def_motion.xml')
    for unit in ET.parse(source / 'def_motion.xml').getroot():
        a = unit.attrib
        metadata['motions'][a['name']] = {
            'resource': a['res'], 'x': float(a.get('x', 0)), 'y': float(a.get('y', 0)),
            'direction': int(a.get('dir', 1)), 'motions': [motion.attrib for motion in unit]}
    # Only traverse timelines actually referenced by the frozen unit motions.
    # The source also contains legacy aircraft entries whose assets are absent.
    record(source / 'def_effectsanim.xml')
    all_effects = {e.attrib['name']: e for e in ET.parse(source / 'def_effectsanim.xml').getroot()}
    names = sorted({motion['effect'] + ' ' + direction
                    for unit in metadata['motions'].values() for motion in unit['motions']
                    if motion.get('effect') for direction in ('left', 'right')})
    metadata['effectTimelines'] = {}
    particle_files, sounds = set(), set()
    for name in names:
        if name not in all_effects:
            raise ValueError(f'Missing unit effect timeline: {name}')
        events = []
        for group in all_effects[name]:
            if group.attrib.get('type') != 'effect':
                raise ValueError(f'Unsupported unit effect list: {name}')
            for event in group:
                values = {key: float(event.attrib.get(key, 0)) for key in ('at', 'x', 'y', 'rot')}
                if not all(math.isfinite(v) for v in values.values()) or values['at'] < 0:
                    raise ValueError(f'Invalid effect timing/position: {name}')
                values.update({key: event.attrib.get(key, '') for key in ('name', 'sound')})
                events.append(values)
                if values['name']:
                    particle_files.add(values['name'])
                if values['sound']:
                    sounds.add(values['sound'])
        metadata['effectTimelines'][name] = events
    record(source / 'eff.xml')
    metadata['atlases']['eff'] = atlas(source, 'eff')
    copy('eff.png')
    metadata['particles'] = {}
    ranges = ('life', 'angle', 'rotangle', 'speed', 'gravity', 'scale', 'rotspeed', 'r', 'g', 'b', 'a')
    for filename in sorted(particle_files):
        record(source / filename)
        emitters = []
        for emitter in ET.parse(source / filename).getroot():
            params = {p.attrib['name']: p for p in emitter}
            settings, image = params['settings'].attrib, params['image'].attrib
            if settings.get('mode') != 'once' or settings.get('type') not in ('point', 'area'):
                raise ValueError(f'Unsupported particle emitter: {filename}')
            if image.get('blend') not in ('alpha', 'add') or image['file'] not in metadata['atlases']['eff']:
                raise ValueError(f'Unresolved particle sprite/blend: {filename}: {image}')
            row = {'life': float(emitter.attrib['life']), 'settings': dict(settings), 'image': dict(image)}
            for key in ranges:
                row[key + 'Range'] = [float(params[key].attrib[x]) for x in ('min', 'max')]
                if not all(math.isfinite(v) for v in row[key + 'Range']) or row[key + 'Range'][0] > row[key + 'Range'][1]:
                    raise ValueError(f'Invalid particle range: {filename}: {key}')
            for key, position in (('timetrack', 'time'), ('lifetrack', 'life')):
                row[key] = [{k: float(v) for k, v in t.attrib.items()} for t in params[key]]
                if not row[key] or any(not math.isfinite(v) for t in row[key] for v in t.values()):
                    raise ValueError(f'Invalid particle track: {filename}: {key}')
                if any(a[position] >= b[position] for a,b in zip(row[key], row[key][1:])):
                    raise ValueError(f'Unordered particle track: {filename}: {key}')
            emitters.append(row)
        metadata['particles'][filename] = emitters
    sounds.update(('sfx_celebrate.wav', 'sfx_lvup2.wav'))
    metadata['sounds'] = sorted(sounds)
    for sound in metadata['sounds']:
        if not sound.endswith('.wav') or Path(sound).name != sound:
            raise ValueError(f'Unsupported sound resource: {sound}')
        copy(sound)
    for music in ('battle1.mp3', 'battle2.mp3', 'battle3.mp3', 'battle4.mp3', 'defeat_music.mp3'):
        copy(music)
    resources = sorted({m['resource'] for m in metadata['motions'].values()})
    missing_leaves = {}
    for name in resources:
        record(source / (name + '.bin'))
        compiled = animation(source / (name + '.bin'))
        sprites = atlas(source, name)
        missing = [item[0] for item in compiled['items'] if item[3] and item[0]+'.png' not in sprites]
        if missing:
            missing_leaves[name] = missing
        (target / (name + '.json')).write_text(json.dumps(compiled, ensure_ascii=False, separators=(',', ':')), encoding='utf-8')
        metadata['atlases'][name] = sprites
        record(source / (name + '.xml'))
        copy(name + '.png')
    for name in ('buildings', 'tiles', 'commandermark', 'image_ui', 'image_recruit', 'image_recruit2', 'image_recruit3', 'princesses_sketch', 'image_complete_hd'):
        record(source / (name + '.xml'))
        metadata['atlases'][name] = atlas(source, name)
        copy(name + '.png')
    copy('map_pt.pkm')
    record(source / 'def_commander.xml')
    metadata['commanders'] = {e.attrib['id']: e.attrib['name'] + '.png'
                              for e in ET.parse(source / 'def_commander.xml').getroot()}
    portrait_atlases = ('commanders1', 'commanders2', 'princesses')
    for name in portrait_atlases:
        record(source / (name + '.xml'))
        metadata['atlases'][name] = atlas(source, name)
        metadata['textures'][name] = name + '.pkm'
        copy(name + '.pkm')
    for name in metadata['commanders'].values():
        if name not in metadata['atlases']['commandermark'] or not any(
                name in metadata['atlases'][atlas] for atlas in portrait_atlases):
            raise ValueError(f'Commander image missing from original portrait atlases: {name}')
    for name, relative in [('font_char_1', 'font_char_1'), ('font_char_2', 'font_char_2'), ('font_char_3', 'font_char_3'), ('font_text_3', 'zh_CN.lproj/font_text_3_cn'),
                           ('font_text_4', 'zh_CN.lproj/font_text_4_cn'),
                           ('font_text_2', 'zh_CN.lproj/font_text_2_cn'),
                           ('font_text_1', 'zh_CN.lproj/font_text_1_cn'), ('font_char_4', 'font_char_4'),
                           ('font_city', 'font_city')]:
        record(source / (relative + '.fnt'))
        data = (source / (relative + '.fnt')).read_bytes()
        count, height = struct.unpack_from('<2I', data)
        if len(data) != 8 + count * 12:
            raise ValueError('Invalid original font record count')
        glyphs = {str(row[0]): list(row[1:]) for row in struct.iter_unpack('<3H2B2bH', data[8:])}
        metadata['fonts'][name] = {'height': height, 'glyphs': glyphs}
        record(source / (relative + '.png'))
        shutil.copyfile(source / (relative + '.png'), target / (name + '.png'))
    fonts = metadata.pop('fonts')
    font_rows = [f'EW4-BITMAP-TEXT 1 {len(fonts)}']
    for name, font in fonts.items():
        png = (target / (name + '.png')).read_bytes()
        if png[:8] != b'\x89PNG\r\n\x1a\n':
            raise ValueError(f'Invalid font atlas PNG: {name}')
        width, height = struct.unpack_from('>2I', png, 16)
        font_rows.append(f'{name} {width} {height} {len(font["glyphs"])}')
        for code, glyph in font['glyphs'].items():
            x, y, w, h, _, _, _ = glyph
            if x + w > width or y + h > height:
                raise ValueError(f'Font glyph outside texture: {name} U+{int(code):04X}')
            font_rows.append(' '.join(map(str, [code, *glyph])))
    font_rows.append('END')
    (target / 'bitmap-fonts.txt').write_text('\n'.join(font_rows) + '\n', encoding='ascii')
    # Retain the original form_game positions/names for the corresponding UI consumers.
    record(source / 'layout-640h.xml')
    form = next(e for e in ET.parse(source / 'layout-640h.xml').getroot() if e.attrib.get('id') == 'form_game')
    resources = next(e for e in form if e.attrib.get('id') == 'group_res')
    # IDs such as image_money also occur in the purchase preview. Keep the resource-bar scope.
    metadata['battleHud'] = {e.attrib['id']: e.attrib for e in resources.iter('Element')}
    for filename, key, build in (
        ('def_construction.xml', 'buildings', lambda root: [[e.attrib['image'] for e in group if 'image' in e.attrib] for group in root]),
        ('def_capital.xml', 'capitals', lambda root: {e.attrib['id']: e.attrib['image'] for e in root}),
        ('def_mapterrain.xml', 'terrain', lambda root: [[e.attrib['image'] for e in group] for group in root]),
    ):
        record(source / filename)
        metadata[key] = build(ET.parse(source / filename).getroot())
    # Selection presentation retains form scopes; duplicate child IDs belong to
    # their containing card, never to a global ID dictionary. Unlocks and starts
    # still come from the C++ career, not these reference descriptions.
    forms = ET.parse(source / 'layout-640h.xml').getroot()
    def form_data(element):
        return {'attributes': element.attrib, 'children': {
            child.attrib['id']: form_data(child) for child in element}}
    metadata['selectionForms'] = {
        name: form_data(next(e for e in forms if e.attrib.get('id') == name))
        for name in ('form_selcampaign', 'form_selconquest', 'form_campaigninfo',
                     'form_compaignlist', 'form_conquestlist', 'form_mainmenu', 'form_playnotice',
                     'form_buymedal', 'form_save')}
    textures = ['tex_campaign_back.pkm'] + [
        group['children'][f'btn_selconq_{i}']['attributes']['tex1']
        for i, group in enumerate(metadata['selectionForms']['form_selconquest']['children'].values(), 1)]
    for filename in textures:
        metadata['textures'][filename] = filename
        copy(filename)
    copy('tex_mainmenu_back_mix2.pkm')
    metadata['textures']['tex_mainmenu_back_mix2.pkm'] = 'tex_mainmenu_back_mix2.pkm'
    record(source / 'zh_CN.lproj/title_hd.xml')
    metadata['mainTitle'] = atlas(source / 'zh_CN.lproj', 'title_hd')['title.png']
    record(source / 'zh_CN.lproj/title_hd.png')
    shutil.copyfile(source / 'zh_CN.lproj/title_hd.png', target / 'main-title.png')
    metadata['textures']['main-title.png'] = 'main-title.png'
    record(source / 'image_flag_hd.xml')
    metadata['atlases']['image_flag_hd'] = atlas(source, 'image_flag_hd')
    copy('image_flag_hd.png')
    record(source / 'zh_CN.lproj/stringtable_cn.ini')
    strings = dict(line.split('=', 1) for line in (source / 'zh_CN.lproj/stringtable_cn.ini').read_text(
        encoding='utf-8-sig').splitlines() if '=' in line)
    aliases={'chi':'大清','mhr':'马拉塔','fr':'法方','gb':'英方','de':'德方'}
    metadata['politicalNames']={tag:(aliases[tag] if tag in aliases else strings['name_'+tag])
                                for group in metadata['countryFlags'].values() for tag in group}
    metadata['conquestResultForm'] = form_data(next(e for e in forms if e.get('id') == 'form_complete'))
    metadata['outcomeForms'] = {
        name: form_data(next(e for e in forms if e.get('id') == name))
        for name in ('form_victorytext', 'form_getgeneraltips')}
    metadata['outcomeText'] = {'princess': strings['title_princesstips']}
    record(source / 'def_princess.xml')
    princess_ids = {e.get('commanderid') for e in ET.parse(source / 'def_princess.xml').getroot()}
    metadata['outcomeCommanderProfiles'] = {
        e.get('id'): [int(e.get('rank', '0')), int(e.get('nobilityrank', '0'))]
        for e in ET.parse(source / 'def_commander.xml').getroot() if e.get('id') in princess_ids}
    metadata['textures']['tex_victory.png'] = 'tex_victory.png'
    copy('tex_victory.png')
    metadata['conquestResultText'] = {key: strings[key] for key in (
        'title_challenge', 'desc_challenge', 'title_conquest_victory', 'title_conquest_lost',
        'text_rule', 'text_year', 'btn_chal_euro', 'btn_chal_amer', 'btn_chal_asia', 'text_gain', 'text_round')}
    # SceneComplete indexes these six pictures by SelConquest, independently of menu card labels.
    metadata['conquestResultPictures'] = [f'tex_conquest_{year}.png' for year in (1793, 1775, 1806, 1809, 1812, 1815)]
    for filename in [*metadata['conquestResultPictures'], 'conquest_asia.png', 'button_conquest_asia.png']:
        metadata['textures'][filename] = filename
        copy(filename)
    record(source / 'def_item.xml')
    metadata['headquartersItems'] = {
        e.attrib['id']: {'image': e.attrib['name'] + '.png', 'name': strings['name_' + e.attrib['name']],
                         'description': strings['desc_' + e.attrib['name']]}
        for e in ET.parse(source / 'def_item.xml').getroot()}
    record(source / 'def_card.xml')
    metadata['purchaseCards'] = {
        e.attrib['id']: dict(e.attrib,
                            armyType=ARMY_NAMES.index(e.attrib['army']) if 'army' in e.attrib else -1,
                            title=strings.get('name_' + e.attrib.get('army', e.attrib['name']), e.attrib['name']),
                            description=strings.get('desc_' + e.attrib.get('army', e.attrib['name']), ''))
        for e in ET.parse(source / 'def_card.xml').getroot()}
    metadata['purchaseForms'] = {
        name: form_data(next(e for e in forms if e.attrib.get('id') == name))
        for name in ('form_recruitunit', 'form_defense', 'form_exchange')}
    # Lists preserve repeated divider IDs in the original message layouts.
    metadata['battleMessageForms'] = {
        name: {'attributes': form.attrib, 'elements': [dict(e.attrib) for e in form]}
        for name in ('form_roundturn', 'form_victory', 'form_talk', 'form_failure')
        for form in forms if form.get('id') == name}
    metadata['headquartersSkills'] = {
        str(i): {'image': f'skill_{i+1:02}.png', 'name': strings[f'name_skill_{i+1:02}'],
                 'description': strings[f'desc_skill_{i+1:02}']}
        for i in range(40)}
    for index in (7, 11, 13):
        metadata['headquartersSkills'][str(index)]['description'] += '。对应兵种主动攻击可选求稳，收窄伤害波动。'
    for record_data in [*metadata['headquartersItems'].values(), *metadata['headquartersSkills'].values()]:
        if record_data['image'] not in metadata['atlases']['image_ui']:
            raise ValueError('Missing headquarters icon: ' + record_data['image'])
    metadata['technologyNames'] = [strings['name_' + name] for name in metadata['armyNames']]
    metadata['unitDescriptions'] = [strings['desc_' + name] for name in metadata['armyNames']]
    metadata['battleInspectionForms'] = {
        name: form_data(next(e for e in forms if e.attrib.get('id') == name))
        for name in ('form_unitinfo', 'form_recruitgeneral')}
    metadata['technologyIcons'] = ['recruit_militia.png', 'recruit_line.png', 'recruit_light.png',
        'recruit_grenadier.png', 'recruit_guard.png', 'recruit_machinegun.png',
        'recruit_lightcavalry.png', 'recruit_heavycavalry.png', 'recruit_musketcavalry.png', 'recruit_armoredcar.png',
        'recruit_lightartillery.png', 'recruit_heavyartillery.png', 'recruit_fortressartillery.png', 'recruit_rocket.png',
        'recruit_cruiser.png', 'recruit_frigate.png', 'recruit_battleship.png', 'recruit_ironclads.png',
        'build_smallfortress.png', 'build_mediumfortress.png', 'build_largefortress.png', 'build_coastalartillery.png']
    record(source / 'global_data.xml')
    defaults = {e.get('name'): int(e.get('value')) for e in ET.parse(source / 'global_data.xml').getroot().find('SettingDatas')}
    metadata['optionsDefaults'] = {'music': defaults['BGVol'], 'sound': defaults['SEVol'],
                                   'speed': defaults['GameSpeed'], 'grid': bool(defaults['ShowGrids'])}
    metadata['homeText'] = {key: strings[key] for key in ('btn2_campaign', 'btn2_conquest', 'btn2_tutorials',
                                                        'btn2_hq', 'btn2_options', 'html_notice')}
    metadata['selectionCountryFlags'] = {}
    for i in range(1, 7):
        file = f'conquest{i}.btl'
        flags = metadata['countryFlags'][file]
        if any(flag + '1.png' not in metadata['atlases']['image_flag_hd'] for flag in flags):
            raise ValueError(f'Missing conquest country flag: {file}')
        metadata['selectionCountryFlags'][file] = {strings['name_' + flag]: flag for flag in flags}
    record(source / 'def_battleline.xml')
    metadata['selectionLines'] = [dict(e.attrib, title=strings['name_' + e.attrib['name']])
                                  for e in ET.parse(source / 'def_battleline.xml').getroot()]
    record(source / 'def_battlelist.xml')
    metadata['selectionBattles'] = {}
    commander_ids = {name.removesuffix('.png'): key for key, name in metadata['commanders'].items()}
    for e in ET.parse(source / 'def_battlelist.xml').getroot():
        for field in ('file', 'file2'):
            if field not in e.attrib:
                continue
            a = e.attrib
            metadata['selectionBattles'][a[field]] = dict(a, description=strings.get('desc_' + a['name'], ''),
                commanderId=int(commander_ids[a['commander']]) if 'commander' in a else -1)
    # Resolve every sprite used by the selected forms at build time. Textures
    # and commander portraits have their own tables; absent assets fail loudly.
    ui_images = {name for atlas_name in ('image_ui', 'image_recruit', 'image_recruit2', 'image_recruit3')
                 for name in metadata['atlases'][atlas_name]}
    def check_form(node):
        # Commercial reward-ad control has no consumer in this independent
        # selection UI. Preserve its layout evidence; do not fake a reward.
        if node['attributes'].get('id') in ('btn_ad', 'image_new_game', 'btn_home', 'btn_email', 'lbox_forms'):
            # External homepage/email services and the reference
            # debug form list have no current home-screen consumer.
            return
        for key in ('frm1', 'name', 'back'):
            value = node['attributes'].get(key, '')
            if value.endswith('.png') and value not in ui_images and value not in metadata['commanders'].values():
                raise ValueError(f'Missing selection image: {value}')
        for child in node['children'].values():
            check_form(child)
    for form in metadata['selectionForms'].values():
        check_form(form)
    check_form(form_data(next(e for e in forms if e.get('id') == 'form_achivement')))
    for section, entries in (additional_visuals or {}).items():
        if metadata[section].keys() & entries.keys():
            raise ValueError(f'Expansion would replace classic {section}')
        metadata[section].update(entries)
    if additional_visuals:
        from world_tactical_1805 import COUNTRIES
        metadata['worldPoliticalNames']={tag:briefing.split(' · ')[0] for tag,_,_,briefing in COUNTRIES}
    from restore_miniatures import package
    package(source,target,metadata,record)
    if additional_visuals:
        figures=Path(__file__).resolve().parents[1]/"artwork/campaign-field/figures"
        metadata["campaignInfantry"]={}
        for country in ("chi","hai","fra","gbr","aus","bav","jap","kor"):
            layout=json.loads((figures/(country+".json")).read_text(encoding="ascii"))
            layout["lineOnly"]=True
            metadata["campaignInfantry"][country]=layout
            for extension in (".json",".png"):
                path=figures/(country+extension)
                inputs["project/artwork/campaign-field/figures/"+path.name]=hashlib.sha256(path.read_bytes()).hexdigest()
            shutil.copyfile(figures/(country+".png"),target/("infantry-"+country+".png"))
        services=figures.parent/"services"
        regions={"eu":"fra gbr aus rus ned pru usa swe bav den che sax",
                 "med":"spa tur por koi nap mar pie egy alg pap",
                 "east":"chi jap kor","india":"mhr per sik","tropic":"hai","river":"sia vnm bur"}
        region_for={tag:region for region,tags in regions.items() for tag in tags.split()}
        if set(region_for)!=set(metadata["worldPoliticalNames"]):
            raise ValueError("The 1805 force catalogue does not cover the playable countries")
        plates={}
        combat_sheets={tag+"-field" for tag in region_for}
        for sheet in sorted(set(region_for) | set(regions) | combat_sheets | {"ferries"}):
            layout_path=services/(sheet+".json")
            image_path=services/(sheet+".png")
            plates[sheet]=json.loads(layout_path.read_text(encoding="ascii"))
            required={5,9,17,18,19,20,21} if sheet in regions else {0,1,2,3,4,6,7,8,10,11,12,13,14,15,16,22}
            if sheet in combat_sheets: required={role for role in required if role<14}
            if sheet=="ferries": required=set(range(8))
            if set(map(int,plates[sheet]))!=required:
                raise ValueError(f"Incomplete battlefield and recruitment figures for {sheet}")
            for path in (image_path,layout_path):
                inputs["project/artwork/campaign-field/services/"+path.name]=hashlib.sha256(path.read_bytes()).hexdigest()
            shutil.copyfile(image_path,target/("forces-"+sheet+".png"))
        ferry_types={"eu":0,"med":1,"east":2,"india":3,"tropic":4,"river":5}
        ferries={tag:ferry_types[region] for tag,region in region_for.items()}
        ferries.update({"rus":6,"swe":6,"den":6,"pru":6,"ned":7})
        metadata["campaignForces"]={"regions":region_for,"ferries":ferries,"plates":plates}
    landmarks=Path(__file__).resolve().parents[1]/"artwork/campaign-field/landmarks.png"
    capitals=landmarks.with_name("capitals.png")
    shutil.copyfile(capitals,target/"field-capitals.png")
    shutil.copyfile(capitals.with_name("commands.png"),target/"field-commands.png")
    shutil.copyfile(capitals.with_name("city_stages.png"),target/"city-stages.png")
    inputs["project/artwork/campaign-field/capitals.png"]=hashlib.sha256(capitals.read_bytes()).hexdigest()
    outskirts=landmarks.with_name("outskirts.png")
    shutil.copyfile(outskirts,target/"outskirts.png")
    inputs["project/artwork/campaign-field/outskirts.png"]=hashlib.sha256(outskirts.read_bytes()).hexdigest()
    woods=landmarks.with_name("woods.png")
    shutil.copyfile(woods,target/"field-woods.png")
    inputs["project/artwork/campaign-field/woods.png"]=hashlib.sha256(woods.read_bytes()).hexdigest()
    shutil.copyfile(landmarks,target/"landmarks.png")
    inputs["project/artwork/campaign-field/landmarks.png"]=hashlib.sha256(landmarks.read_bytes()).hexdigest()
    from compile_art_interfaces import compile_interfaces
    inputs.update(compile_interfaces(target))
    from visual_grid import pack_maps
    metadata["maps"], tables = pack_maps(metadata["maps"])
    for filename, content in tables.items():
        (target / filename).write_bytes(content)
    (target / 'catalog.json').write_text(json.dumps(metadata, ensure_ascii=False, separators=(',', ':')), encoding='utf-8')
    return {'inputs': inputs, 'missing_animation_leaves': missing_leaves,
            'outputs': {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(target.iterdir())}}
