"""Capture offline script witnesses from the frozen EW4 1.4.50 x86_64 rules."""

import argparse
import hashlib
import struct
import xml.etree.ElementTree as ElementTree
from pathlib import Path

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_PROT_READ, UC_PROT_WRITE
from unicorn.x86_const import UC_X86_REG_RAX, UC_X86_REG_RDI, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP


LIBRARY_HASH = "9bad696c7f3b2aa943e778cd11255eebf2c1c492ccc747383f9559f287b26b2b"
IMAGE = 0x1000000
HEAP = 0x4000000
UNIT = HEAP + 0x4000
PROPERTY = HEAP + 0x3000
MAP = HEAP + 0x6000
TILES = HEAP + 0x40000
RNG = IMAGE + 0x22C880
SEEDS = (0, 1, 0x1234, 0xFFFFFFFFFFFFFFFF)


class Original:
    def __init__(self, library):
        if hashlib.sha256(library.read_bytes()).hexdigest() != LIBRARY_HASH:
            raise ValueError("Expected the frozen 1.4.50 (27) x86_64 library")
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        with library.open("rb") as source:
            for segment in ELFFile(source).iter_segments():
                if segment["p_type"] != "PT_LOAD":
                    continue
                address = IMAGE + segment["p_vaddr"]
                start = address & ~4095
                end = (address + segment["p_memsz"] + 4095) & ~4095
                self.cpu.mem_map(start, end - start)
                self.cpu.mem_write(address, segment.data())
        self.cpu.mem_map(HEAP, 0x400000, UC_PROT_READ | UC_PROT_WRITE)
        manager, content, bucket, node = HEAP, HEAP + 0x1000, HEAP + 0x2800, HEAP + 0x2900
        self.put(IMAGE + 0x22DAE0, "Q", manager)
        self.put(manager + 0x110, "Q", content)
        self.put(content + 0x20, "QQI", IMAGE + 0x32A00, bucket, 1)
        self.put(bucket, "Q", node)
        if bytes(self.cpu.mem_read(IMAGE + 0x1ABDF3, 10)) != b"GameRound\0":
            raise ValueError("GameRound key does not match the original caller")
        self.put(node, "I", self.call(0x32A00, IMAGE + 0x1ABDF3) & 0xFFFFFFFF)
        self.put(node + 0x10, "Q", PROPERTY)
        definition, country = HEAP + 0x4800, HEAP + 0x5000
        self.put(UNIT + 8, "QQ", definition, country)
        self.put(definition + 0x14, "ii", 100, 6)
        self.put(UNIT + 0x20, "ii", 100, 100)

    def put(self, address, fmt, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, address, fmt):
        parser = struct.Struct("<" + fmt)
        return parser.unpack(self.cpu.mem_read(address, parser.size))

    def call(self, entry, first, second=0):
        stack = HEAP + 0x3FFFE8
        stop = IMAGE + 0x1000
        self.put(stack, "Q", stop)
        self.cpu.reg_write(UC_X86_REG_RSP, stack)
        self.cpu.reg_write(UC_X86_REG_RDI, first)
        self.cpu.reg_write(UC_X86_REG_RSI, second)
        self.cpu.emu_start(IMAGE + entry, stop, count=10000)
        if self.cpu.reg_read(UC_X86_REG_RIP) != stop:
            raise RuntimeError(f"Original function {entry:#x} did not return")
        return self.cpu.reg_read(UC_X86_REG_RAX)

    def order(self, behavior, pending, deadline):
        states = []
        for turn in (deadline - 1, deadline, deadline + 1):
            self.put(UNIT + 0x64, "iii", behavior, pending, deadline)
            self.put(PROPERTY + 0x18, "i", turn)
            self.call(0x52930, UNIT)
            states.extend((self.get(UNIT + 0x64, "i")[0], self.get(UNIT + 0x6C, "i")[0]))
            if turn == deadline:
                self.put(PROPERTY + 0x18, "i", turn + 1)
                self.call(0x52930, UNIT)
                states.extend((self.get(UNIT + 0x64, "i")[0], self.get(UNIT + 0x6C, "i")[0]))
        return states

    def set_map(self, world, starting_fire):
        magic, version, width, height = struct.unpack_from("<4siii", world)
        count = width * height
        if magic != b"YSAE" or version != 1 or len(world) != 16 + 12 * count or not 0 < count <= 8192:
            raise ValueError("Unexpected private world layout")
        collection, pointers = HEAP + 0x7000, HEAP + 0x12000
        self.put(MAP + 0x100, "ii", width, height)
        self.put(MAP + 0x168, "Q", collection)
        self.put(collection + 0x20, "QQ", pointers, pointers + count * 8)
        self.put(pointers, f"{count}Q", *(TILES + index * 256 for index in range(count)))
        packed = bytearray(count * 256)
        for index in range(count):
            packed[index * 256 + 0x1C] = world[16 + index * 12]
        for index, intensity in starting_fire:
            if not 0 <= index < count:
                raise ValueError("Initial fire outside world")
            struct.pack_into("<i", packed, index * 256 + 0x50, intensity)
        self.cpu.mem_write(TILES, bytes(packed))
        return count

    def fire_cells(self, count):
        packed = self.cpu.mem_read(TILES, count * 256)
        cells = []
        for tile in range(count):
            intensity, = struct.unpack_from("<i", packed, tile * 256 + 0x50)
            if intensity:
                cells.extend((tile, intensity))
        return cells


def original_rows(original, assets):
    dialogues = {int(row.attrib["id"]) for row in ElementTree.parse(assets / "def_dialogues.xml").getroot()}
    worlds = {1: (assets / "europe.bin").read_bytes(), 2: (assets / "america.bin").read_bytes()}
    yield ("EW4-CLASSIC-SCRIPTS", 1)
    for scenario in sorted(assets.glob("*.btl")):
        data = scenario.read_bytes()
        header = struct.unpack_from("<18i", data)
        army_start = 72 + 180 * header[6] + header[4] * header[5] + 16 * header[7]
        state_start = army_start + 32 * header[8]
        event_start = state_start + 8 * header[16] + 116 * header[10] + 108 * header[14]
        if header[0] != 2 or event_start + 44 * header[9] != len(data):
            raise ValueError(f"Unexpected scenario layout in {scenario.name}")
        yield ("SCENARIO", scenario.name)
        for index in range(header[8]):
            offset = army_start + 32 * index
            tile, = struct.unpack_from("<h", data, offset)
            deadline, = struct.unpack_from("<h", data, offset + 28)
            if deadline > 0:
                behavior, pending = data[offset + 20], data[offset + 30]
                yield ("ORDER", tile, behavior, pending, deadline, *original.order(behavior, pending, deadline))
        states = [struct.unpack_from("<ii", data, state_start + 8 * index) for index in range(header[16])]
        events = [struct.unpack_from("<6i", data, event_start + 44 * index) for index in range(header[9])
                  if data[event_start + 44 * index + 40] == 0]
        rounds = sorted({turn for _, kind, effect, turn, _, _ in events if kind == 2 and effect == 5})
        for turn in rounds:
            for seed in SEEDS:
                cell_count = original.set_map(worlds[header[1]], states)
                original.put(RNG, "Q", seed)
                consumed = []
                for event_id, kind, effect, deadline, dialogue, target in events:
                    if kind != 2 or deadline != turn:
                        continue
                    consumed.append(event_id)
                    if effect == 5:
                        original.call(0x86B60, MAP, target)
                    if dialogue in dialogues:
                        yield ("BATCH", turn, seed, dialogue, original.get(RNG, "Q")[0], len(consumed),
                               *consumed, "FIRE", *original.fire_cells(cell_count))
                        consumed.clear()
                yield ("BATCH", turn, seed, -1, original.get(RNG, "Q")[0], len(consumed),
                       *consumed, "FIRE", *original.fire_cells(cell_count))
    yield ("END",)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    rows = [" ".join(map(str, row)) for row in original_rows(Original(args.library), args.assets)]
    with args.output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write("\n".join(rows) + "\n")
