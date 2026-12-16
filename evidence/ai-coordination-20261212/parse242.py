"""Rejoin first planning, command settlement and the next physical inventory in passive 242 logs."""
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path
import csv


@dataclass(frozen=True)
class Task:
    sector: int
    target: int
    mission: int
    started: int
    checked: int
    priority: int
    money: int
    industry: int
    food: int
    assigned: tuple

    @property
    def key(self):
        return (self.sector, self.mission, self.target)


@dataclass(frozen=True)
class Formation:
    tile: int
    sector: int
    movement: int
    health: int
    kind: int


@dataclass
class State:
    step: int
    turn: int
    seat: int
    area: int
    objective: int
    mission: int
    reserve: int
    money: int
    industry: int
    food: int
    width: int
    orders: dict = field(default_factory=dict)
    units: dict = field(default_factory=dict)
    jobs: dict = field(default_factory=dict)
    origin: dict = field(default_factory=dict)


@dataclass
class Duty:
    start: State = None
    decision: State = None
    end: State = None
    plans: list = field(default_factory=list)
    commands: list = field(default_factory=list)
    review: list = field(default_factory=list)
    surge: list = field(default_factory=list)
    bits: int = -1
    budget: int = -1


def rows(f):
    with Path(f).open(encoding="utf8") as stream:
        yield from csv.reader(stream, delimiter="\t")


def table(f, name):
    with (Path(f) / (name+".tsv")).open(encoding="utf8") as stream:
        yield from csv.DictReader(stream, delimiter="\t")


def read(segment, label):
    own = {}
    current = None
    for row in rows(segment / (label+".out.stderr")):
        kind = row[0]
        if kind == "M":
            s = State(*map(int,row[2:]))
            k = s.turn, s.seat
            if row[1] == "b":
                assert current is None and k not in own
                current = own[k] = Duty(s)
            elif row[1] == "n":
                assert own[k] is current and current.decision is None
                current.decision = s
            else:
                assert row[1] == "e" and own[k] is current
                current.end = s
                current = None
        elif kind == "Y":
            uid = int(row[1])
            assert uid > 0 and uid not in s.units
            s.units[uid] = Formation(*map(int,row[2:]))
        elif kind == "J":
            d = Task(*map(int,row[1:10]), tuple(tuple(map(int,p.split(","))) for p in row[10:]))
            assert d.sector not in s.orders
            s.orders[d.sector] = d
            for uid, origin in d.assigned:
                assert uid > 0 and uid not in s.jobs
                s.jobs[uid], s.origin[uid] = d, origin
        elif kind == "Q":
            assert current and not current.review
            current.review = row
        elif kind == "U":
            assert current and not current.surge
            current.surge = tuple(map(int,row[1:]))
        elif kind == "N":
            if row[3] == "meter_nodes":
                current.budget = int(row[4])
            elif row[3] == "meter_bits":
                current.bits = int(row[4])
        elif current and kind in ("L","A"):
            assert current.start.seat == int(row[2])
            if kind == "L":
                current.plans.append(row)
            else:
                current.commands.append((int(row[1]),row[3],*map(int,row[4:])))
    assert current is None
    for k,d in own.items():
        assert len(d.review) == 9 and d.start.units == d.decision.units
        assert all(len(s.orders) == s.width for s in (d.start, d.decision, d.end))
        assert (int(d.review[1]), int(d.review[2]), int(d.review[5])) == (d.decision.step,k[1],d.budget)
        if d.review[-1] == "0":
            assert d.budget <= 96 and d.bits == 3
        else:
            assert d.budget <= 192 and d.bits in (0, 2, 3)
    return own
