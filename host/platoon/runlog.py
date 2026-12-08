"""Reading the files of one run (QNX guest or reference simulation).

A run directory holds the inputs (platoon.conf, scenario.csv, run.yaml) and the logs
(world.csv, truck<i>.csv, events.csv, v2v.csv) written by core/logrow.c. On the QNX
guest each truck process writes its own events to events_truck<i>.csv, and the world
writes "done" (a few health counters) when the run is over.
"""

from __future__ import annotations

import csv
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import numpy as np
import yaml

MODES = ["INIT", "CACC", "ACC", "FALLBACK", "EMERGENCY", "LEAD"]
FF_NAMES = ["none", "zoh", "ca", "kalman", "mlp"]
CAUSE_GAP_BRAKE = 0x01
CAUSE_GAP_HOLD = 0x02
CAUSE_CTRL_STALE = 0x04
CAUSE_CTRL_BAD = 0x08
CAUSE_RADAR_STALE = 0x10
CAUSE_CLAMP = 0x20
CAUSE_V2V_STALE = 0x40
SRC_NAMES = ["none", "truck", "gone", "watchdog", "scenario"]


def read_conf(path: Path) -> dict[str, str]:
    conf: dict[str, str] = {}
    for line in Path(path).read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        k, _, v = line.partition("=")
        conf[k.strip()] = v.strip()
    return conf


def conf_float(conf: dict[str, str], key: str, i: int | None = None) -> float:
    value = conf[key]
    if i is None:
        return float(value)
    items = value.split(",")
    return float(items[i] if len(items) > 1 else items[0])


def _load_csv(path: Path) -> np.ndarray | None:
    if not path.exists() or path.stat().st_size == 0:
        return None
    with open(path, newline="") as f:
        header = f.readline()
    if not header.strip():
        return None
    try:
        data = np.genfromtxt(path, delimiter=",", names=True, invalid_raise=False)
    except ValueError:
        return None
    if data.size == 0:
        return None
    return np.atleast_1d(data)


@dataclass
class Run:
    path: Path
    conf: dict[str, str]
    meta: dict[str, Any]
    health: dict[str, float]
    world: np.ndarray
    trucks: dict[int, np.ndarray]
    events: list[dict[str, Any]]
    v2v: np.ndarray | None
    n: int = field(init=False)

    def __post_init__(self) -> None:
        self.n = int(self.conf["platoon.n"])

    def truck_world(self, i: int) -> np.ndarray:
        return self.world[self.world["truck"] == i]

    def events_named(self, prefix: str) -> list[dict[str, Any]]:
        return [e for e in self.events if e["event"].startswith(prefix)]


def load(path: str | Path) -> Run:
    path = Path(path)
    conf = read_conf(path / "platoon.conf")
    meta = {}
    if (path / "run.yaml").exists():
        meta = yaml.safe_load((path / "run.yaml").read_text()) or {}
    world = _load_csv(path / "world.csv")
    if world is None:
        raise FileNotFoundError(f"{path}: no world.csv")
    trucks = {}
    n = int(conf["platoon.n"])
    for i in range(1, n):
        t = _load_csv(path / f"truck{i}.csv")
        if t is not None:
            trucks[i] = t
    events: list[dict[str, Any]] = []
    for ev_file in [path / "events.csv", *sorted(path.glob("events_truck*.csv"))]:
        if not ev_file.exists():
            continue
        with open(ev_file, newline="") as f:
            for row in csv.DictReader(f):
                try:
                    events.append({"t": float(row["t_s"]), "truck": int(row["truck"]),
                                   "event": row["event"], "value": float(row["value"])})
                except (KeyError, ValueError, TypeError):
                    continue
    events.sort(key=lambda e: e["t"])
    health: dict[str, float] = {}
    if (path / "done").exists():
        for line in (path / "done").read_text().splitlines():
            k, _, v = line.partition(" ")
            try:
                health[k] = float(v)
            except ValueError:
                continue
    v2v = _load_csv(path / "v2v.csv")
    return Run(path, conf, meta, health, world, trucks, events, v2v)
