"""Encode the EWG3 world payload and its trailing checksum."""
import struct
import zlib
from world_1805_setup import COUNTRIES_1805, SEA_LANES_1805, STRAITS_1805, TAG_TO_ID


def encode_world(*, corps_defs, height, hub_prov_ids, hub_resolved, proj, provinces, tiles, width):
    def pack_str(s: str) -> bytes:
        b = s.encode("utf-8")
        return struct.pack("<H", len(b)) + b

    # 1805 Wars & Treaties: War of the Third Coalition
    # War: war_id=1, name, attackers=[uk, aus, rus, swe], defenders=[fra, ita, spa, bav]
    wars = [
        (1, "第三次反法同盟战争", "War of the Third Coalition",
         [TAG_TO_ID["uk"], TAG_TO_ID["aus"], TAG_TO_ID["rus"], TAG_TO_ID["swe"], TAG_TO_ID["nap"], TAG_TO_ID["pie"]],
         [TAG_TO_ID["fra"], TAG_TO_ID["ita"], TAG_TO_ID["spa"], TAG_TO_ID["bav"], TAG_TO_ID["rhc"], TAG_TO_ID["pol"]]),
    ]
    # Treaties: kind 0=alliance, 1=truce, 2=trade, 3=subsidy, 4=access, 5=vassal, 6=embargo
    treaties = [
        (1, 0, TAG_TO_ID["fra"], TAG_TO_ID["spa"], 999, 0),    # Franco-Spanish Alliance (1805!)
        (2, 0, TAG_TO_ID["fra"], TAG_TO_ID["ita"], 999, 0),    # Franco-Italian Alliance
        (3, 5, TAG_TO_ID["fra"], TAG_TO_ID["hol"], 999, 15),   # Batavian Republic client/ally
        (4, 0, TAG_TO_ID["fra"], TAG_TO_ID["bav"], 999, 0),    # Bavarian French alliance
        (5, 0, TAG_TO_ID["uk"], TAG_TO_ID["aus"], 999, 0),     # Third Coalition
        (6, 0, TAG_TO_ID["uk"], TAG_TO_ID["rus"], 999, 0),
        (7, 0, TAG_TO_ID["aus"], TAG_TO_ID["rus"], 999, 0),
        (8, 3, TAG_TO_ID["uk"], TAG_TO_ID["aus"], 32, 35),     # British gold subsidy to Austria
        (9, 3, TAG_TO_ID["uk"], TAG_TO_ID["rus"], 32, 35),     # British gold subsidy to Russia
        (10, 2, TAG_TO_ID["usa"], TAG_TO_ID["fra"], 60, 0),    # Trade access post-Louisiana
        (11, 5, TAG_TO_ID["fra"], TAG_TO_ID["rhc"], 999, 10),  # Confederation of the Rhine protectorate
        (12, 5, TAG_TO_ID["fra"], TAG_TO_ID["pol"], 999, 10),  # Polish Legions ally
        (13, 5, TAG_TO_ID["spa"], TAG_TO_ID["mex"], 999, 20),  # Viceroyalty of New Spain
    ]

    buf = bytearray()
    buf += b"EWG3"
    buf += struct.pack(
        "<IIIBHBHHHHHHHH",
        1,              # format version
        width,
        height,
        1,              # wrap_east_west
        1805,           # start year
        3,              # start quarter
        len(COUNTRIES_1805),
        len(provinces),
        len(hub_resolved),
        len(STRAITS_1805),
        len(corps_defs),
        len(SEA_LANES_1805),
        len(wars),
        len(treaties),
    )
    # Projection curves (256 + 128 floats for shader/UI coordinate display)
    for i in range(256):
        buf += struct.pack("<f", proj.u_to_lon(i / 256.0))
    for i in range(128):
        buf += struct.pack("<f", proj.v_to_lat(i / 127.0))

    # Countries
    cap_tiles: dict[int, int] = {}
    for _, best_t, sov_id, hub in hub_resolved:
        if hub[9]:
            cap_tiles[sov_id] = best_t

    for row in COUNTRIES_1805:
        cid, tag, zh, en, rgba_c, brgb, ai, maj, ag, mon, ind, fd, tech = row
        cap_t = cap_tiles.get(cid, -1)
        buf += struct.pack("<i4s", cid, tag.encode("ascii").ljust(4, b"\0")[:4])
        buf += pack_str(zh) + pack_str(en)
        buf += struct.pack("<7Bi3B3i4B", *rgba_c, *brgb, cap_t, ai, maj, ag, mon, ind, fd, *tech)

    # Provinces
    for pid, zh, en, reg, sov_id, cap_t, manp in provinces:
        buf += struct.pack("<i", pid)
        buf += pack_str(zh) + pack_str(en) + pack_str(reg)
        buf += struct.pack("<iiH", sov_id, cap_t, manp)

    # Hubs / Cities
    for idx_h, best_t, sov_id, hub in hub_resolved:
        zh, en, reg, stag, lon, lat, kind, lvl, mkt, is_cap, is_piv, garr = hub
        buf += struct.pack("<iiiBBBB", idx_h, best_t, hub_prov_ids[idx_h], kind, lvl, mkt, (1 if is_cap else 0) | (2 if is_piv else 0))
        buf += pack_str(zh) + pack_str(en)

    # Straits
    for sid, zh, en, stag, slon, slat in STRAITS_1805:
        sc, sr = proj.to_hex(slon, slat, width, height)
        buf += struct.pack("<iii", sid, sr * width + sc, TAG_TO_ID[stag])
        buf += pack_str(zh) + pack_str(en)

    # Sea Lanes (waypoint tile IDs)
    for route in SEA_LANES_1805:
        wps = []
        for lon, lat in route:
            wc, wr = proj.to_hex(lon, lat, width, height)
            wps.append(wr * width + wc)
        buf += struct.pack("<H", len(wps))
        for wt in wps:
            buf += struct.pack("<i", wt)

    # Corps & initial units
    for cidx, (sov_id, zh, en, best_t, cmd_id, cmd_name, okind, is_navy, utypes) in enumerate(corps_defs):
        buf += struct.pack("<iiiBiB", cidx + 1, sov_id, best_t, okind, cmd_id, 1 if is_navy else 0)
        buf += pack_str(zh) + pack_str(en) + pack_str(cmd_name)
        buf += struct.pack("<B", len(utypes))
        for ut in utypes:
            buf += struct.pack("<B", ut)

    # Wars & Treaties
    for wid, zh, en, atks, defs in wars:
        buf += struct.pack("<iHH", wid, len(atks), len(defs))
        buf += pack_str(zh) + pack_str(en)
        for a in atks:
            buf += struct.pack("<i", a)
        for d in defs:
            buf += struct.pack("<i", d)

    for tid_t, tkind, ca, cb, exp, gpt in treaties:
        buf += struct.pack("<iBiiii", tid_t, tkind, ca, cb, exp, gpt)

    # Pack exact 16-byte per-tile grid
    for t in tiles:
        buf += struct.pack("<BBBBhhhBBhH", *t)

    crc = zlib.crc32(buf) & 0xFFFFFFFF
    buf += struct.pack("<I", crc)
    return buf
