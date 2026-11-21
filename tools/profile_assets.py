"""Compile career progression and economy tables and their persistent content identities."""
import hashlib
import struct
import xml.etree.ElementTree as ET
from pathlib import Path

def stage_profile_assets(source, assets, entries, strings):
    # Supplemental profile rules are bound separately so existing battle saves
    # retain their original content identity. Not an original academy offer roll.
    recruits = [(int(e.attrib['id']), int(e.attrib['price']))
                for e in ET.parse(source/'def_commander.xml').getroot()
                if e.attrib.get('drawlots') == '1' and 'price' in e.attrib]
    recruitment = 'EW4-RECRUITMENT 1 '+str(len(recruits))+'\n'+''.join(f'{i} {p}\n' for i,p in recruits)
    (assets/'recruitment.txt').write_text(recruitment, encoding='ascii')
    profile_id = hashlib.sha256(recruitment.encode('ascii')).hexdigest()
    (assets/'profile-content-id.txt').write_text(profile_id, encoding='ascii')

    # The original academy also draws unpriced high-star commanders, sold for badges.
    # Preserve the old recruitment identity for existing profiles.
    badge_prices = [0, 0, 0, 3, 3, 4, 6, 8]
    academy_rows = []
    for e in ET.parse(source/'def_commander.xml').getroot():
        if e.get('drawlots') != '1':
            continue
        star = int(e.get('star'))
        if not 1 <= star <= len(badge_prices):
            raise ValueError('Unverified academy star price: '+str(star))
        academy_rows.append((int(e.get('id')), star, int(e.get('price', '0')), badge_prices[star-1]))
    academy_rows.sort()
    academy = 'EW4-ACADEMY 1 '+str(len(academy_rows))+'\n'+''.join(' '.join(map(str,row))+'\n' for row in academy_rows)
    (assets/'academy.txt').write_text(academy, encoding='ascii')
    academy_id = hashlib.sha256(academy.encode('ascii')).hexdigest()
    (assets/'academy-content-id.txt').write_text(academy_id, encoding='ascii')

    # Campaign progress has its own immutable data identity. Battle assets and the
    # already deployed recruitment identity remain byte-for-byte compatible.
    campaign_rows = []
    campaign_titles = {}
    for entry in entries.values():
        if not entry['file'].startswith('campaign'):
            continue
        line, mission = (int(n)-1 for n in entry['name'].split(' zone '))
        countries = entry.get('countries', '-').split(',')
        for alternate, key in enumerate(['file', 'file2']):
            if key not in entry:
                continue
            filename = entry[key]
            header = struct.unpack('<18i', (source/filename).read_bytes()[:72])
            campaign_rows.append(f"{filename} {line} {mission} {entry.get('hide','0')} {alternate} "
                                 f"{int(len(countries)>1)} {header[12]} {header[13]} {countries[alternate]}")
            campaign_titles[filename] = strings.get('name_'+entry['name'],filename)
    campaign_text = 'EW4-CAMPAIGNS 1 '+str(len(campaign_rows))+'\n'+'\n'.join(campaign_rows)+'\n'
    (assets/'campaigns.txt').write_text(campaign_text, encoding='ascii')
    campaign_id = hashlib.sha256(campaign_text.encode('ascii')).hexdigest()
    (assets/'campaign-content-id.txt').write_text(campaign_id, encoding='ascii')

    # Campaign technology has a separate identity; upgrading an existing career
    # preserves its original byte backups and initializes only this previously absent state.
    technology_prices = [[0, 3, 6, 12], [1, 4, 7, 13], [2, 5, 8, 14], [3, 6, 9, 15], [4, 7, 10, 16], [8, 9, 12, 18], [0, 4, 8, 15], [3, 6, 10, 17], [6, 8, 12, 19], [9, 10, 14, 21], [0, 5, 10, 18], [4, 7, 12, 20], [7, 9, 14, 22], [10, 11, 16, 24], [0, 6, 12, 21], [5, 8, 14, 23], [8, 10, 16, 25], [11, 12, 18, 27], [0, 12, 18, 22], [6, 15, 20, 25], [12, 20, 25, 30], [0, 10, 16, 20], [0, 8, 16, 24], [0, 15, 25, 35], [0, 12, 20, 30], [0, 8, 12, 16]]
    technology_levels = [[0] * 26 for _ in range(6)]
    seen = set()
    for zone in ET.parse(source/'def_warzonetech.xml').getroot():
        line = int(zone.get('id'))
        for entry in zone:
            key = (line, int(entry.get('id')))
            if key in seen or not 0 <= key[0] < 6 or not 0 <= key[1] < 26:
                raise ValueError('Invalid campaign technology definition')
            seen.add(key)
            technology_levels[key[0]][key[1]] = int(entry.get('level'))
    if len(seen) != 156:
        raise ValueError('Incomplete campaign technology baseline')
    technology_text = 'EW4-TECHNOLOGY-CATALOG 1\n' + ''.join(
        ' '.join(map(str,row))+'\n' for row in technology_levels + technology_prices)
    (assets/'technology.txt').write_text(technology_text, encoding='ascii')
    (assets/'technology-content-id.txt').write_text(hashlib.sha256(technology_text.encode('ascii')).hexdigest(), encoding='ascii')

    # The six real selection entries use their filename number as the original
    # SelConquest index. Continent comes from the referenced map definition.
    continents = {'europe': 0, 'america': 1, 'asia': 2}
    map_continents = {int(e.attrib['id']): continents[e.attrib['continent']]
                      for e in ET.parse(source/'def_map.xml').getroot()}
    conquest_rows = []
    for index in range(6):
        filename = f'conquest{index+1}.btl'
        header = struct.unpack('<18i', (source/filename).read_bytes()[:72])
        conquest_rows.append(f'{filename} {index} {map_continents[header[1]]}')
    princesses = sorted((e.attrib for e in ET.parse(source/'def_princess.xml').getroot()), key=lambda e:int(e['id']))
    conquest_text = 'EW4-CONQUESTS 1 6\n'+'\n'.join(conquest_rows)+'\n'+''.join(
        f"{p['id']} {p['commanderid']} {continents[p['continent']]} {p['reignyears']}\n" for p in princesses)
    (assets/'conquests.txt').write_text(conquest_text, encoding='ascii')
    conquest_id = hashlib.sha256(conquest_text.encode('ascii')).hexdigest()
    (assets/'conquest-content-id.txt').write_text(conquest_id, encoding='ascii')

    # Presentation labels do not change rule data or invalidate an existing save.
    # Keep their hashes in the build receipt separately from the rule content ID.
    item_entries = [e.attrib for e in ET.parse(source/'def_item.xml').getroot()]
    item_text = 'EW4-ITEMS 1 '+str(len(item_entries))+'\n'+''.join(
        f"{e['id']} {e['price']} {e.get('consumable','0')} {e.get('flag','0')}\n"
        for e in sorted(item_entries, key=lambda e:int(e['id'])))
    (assets/'items.txt').write_text(item_text, encoding='ascii')
    item_id = hashlib.sha256(item_text.encode('ascii')).hexdigest()
    (assets/'item-content-id.txt').write_text(item_id, encoding='ascii')
    file_hashes = {
        'recruitment.txt': profile_id,
        'campaigns.txt': campaign_id,
        'items.txt': item_id,
        'conquests.txt': conquest_id,
        'academy.txt': academy_id,
        'technology.txt': hashlib.sha256(technology_text.encode('ascii')).hexdigest(),
    }
    return file_hashes, campaign_titles, item_entries
