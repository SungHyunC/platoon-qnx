"""The experiments of docs/SPEC.md (P1-P5) as data, a runner and the per-run summary.

    python -m platoon.experiments list [EXP]
    python -m platoon.experiments run EXP [--target qnx|refsim] [--only NAME] [--out DIR]
    python -m platoon.experiments summary EXP [--target qnx|refsim] [--out DIR]

EXP is P1..P5 (or "all"). A run is one configuration, one seed and its faults, named
<config>_s<seed>. On the QNX guest a fault is a shell line (scripts/qnx_run.sh); the
reference simulation has its own fault syntax and runs only P1-P3, whose settings it
reproduces exactly. Raw logs go to DIR/<target>/<run> (default experiments/runs, not
committed); the summary of an experiment goes to experiments/summary/<exp>_<target>.csv
and .json.

Before each QNX run the runner waits while the pause file exists ($PLATOON_PAUSE,
default ~/.platoon_pause): another user of the host can ask for a quiet machine.
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import re
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import numpy as np

from . import config, metrics, qnx, refsim, runlog

ROOT = config.ROOT
RUNS = ROOT / "experiments" / "runs"
SUMMARY = ROOT / "experiments" / "summary"
PAUSE = Path(os.environ.get("PLATOON_PAUSE", str(Path.home() / ".platoon_pause")))
# A run starts only when the host's 1-minute load average is below this: the guest's
# virtual CPUs are threads of the host, and other work on the host delays them.
MAX_LOAD = float(os.environ.get("PLATOON_MAX_LOAD", "8"))

HOG = "bin/platoonctl wait 25 && bin/cpuhog -n 4 -p {p} -d 20"
KILL_TRUCK = "bin/platoonctl wait 20 && bin/platoonctl kill 30 $(bin/platoonctl pid {i})"
KILL_PROC = ("bin/platoonctl wait 20 && "
             "bin/platoonctl kill 30 $(pidin -p {name} -F %a | tail -1)")


@dataclass
class Config:
    exp: str
    name: str
    overrides: dict[str, Any]
    seeds: list[int]
    qnx_faults: list[str] = field(default_factory=list)
    sim: bool = True               # the reference simulation can run it as it is
    note: str = ""


def _p1() -> list[Config]:
    acc08 = {"ctrl.mode": "acc", "ctrl.h_acc_s": 0.8}
    return [
        Config("P1", "p1_cacc08", {}, [1, 2, 3]),
        Config("P1", "p1_acc16", {"ctrl.mode": "acc", "init.h_s": 1.6}, [1, 2, 3]),
        Config("P1", "p1_acc08", acc08, [1, 2, 3]),
        Config("P1", "p1_acc08_nosup", {**acc08, "sup.enabled": 0}, [1]),
        Config("P1", "p1_cacc08_nosup", {"sup.enabled": 0}, [1]),
    ]


def _link(d_ms: int, loss_pct: int) -> dict[str, Any]:
    return {"v2v.delay_s": d_ms / 1000.0, "v2v.loss": loss_pct / 100.0}


def _p2() -> list[Config]:
    out = []
    for d in (20, 100, 200, 400):
        for loss in (0, 10, 20, 30):
            out.append(Config("P2", f"p2_d{d:03d}_l{loss:02d}", _link(d, loss), [1]))
    for d, loss in ((100, 0), (400, 0), (100, 30), (400, 30)):
        for ff in ("none", "zoh", "ca", "kalman"):
            out.append(Config("P2", f"p2_d{d:03d}_l{loss:02d}_ff{ff}",
                              {**_link(d, loss), "ff.kind": ff}, [1]))
    for d, loss in ((20, 0), (400, 30)):
        out.append(Config("P2", f"p2_d{d:03d}_l{loss:02d}_nosup",
                          {**_link(d, loss), "sup.enabled": 0}, [1]))
    return out


def _p3() -> list[Config]:
    black = {"v2v.blackout_start_s": 29.5, "v2v.blackout_dur_s": 3.0}
    return [
        Config("P3", "p3_black", black, [1, 2, 3]),
        Config("P3", "p3_black_nosup", {**black, "sup.enabled": 0}, [1]),
    ]


def _p4() -> list[Config]:
    out = [Config("P4", f"p4_hog{p}", {}, [1, 2], [HOG.format(p=p)], sim=False)
           for p in (15, 40, 58)]
    out.append(Config("P4", "p4_hog61", {}, [1], [HOG.format(p=61)], sim=False,
                      note="beyond the design: the supervisors are starved"))
    return out


def _p5() -> list[Config]:
    return [
        Config("P5", "p5_kill_truck2", {}, [1, 2, 3], [KILL_TRUCK.format(i=2)], sim=False),
        Config("P5", "p5_kill_pred", {}, [1, 2, 3], [KILL_PROC.format(name="predictor")],
               sim=False),
        Config("P5", "p5_kill_v2v", {}, [1, 2, 3], [KILL_PROC.format(name="v2vlink")],
               sim=False),
    ]


EXPERIMENTS = {"P1": _p1, "P2": _p2, "P3": _p3, "P4": _p4, "P5": _p5}


def configs(exp: str) -> list[Config]:
    if exp == "all":
        return [c for f in EXPERIMENTS.values() for c in f()]
    return EXPERIMENTS[exp.upper()]()


def runs_of(c: Config) -> list[tuple[str, int]]:
    return [(f"{c.name}_s{s}", s) for s in c.seeds]


# ---- per-experiment measures from the events and logs ------------------------------

def _first(events: list[dict[str, Any]], truck: int, what: str, t_from: float) -> float | None:
    for e in events:
        if e["truck"] == truck and e["event"] == what and e["t"] >= t_from:
            return float(e["t"])
    return None


def kill_time(run_dir: Path) -> float | None:
    """Scenario time printed by `platoonctl kill` in the fault's log."""
    for f in sorted(run_dir.glob("fault*.log")):
        m = re.search(r"at scenario time (-?[0-9.]+) s", f.read_text(errors="replace"))
        if m:
            return float(m.group(1))
    return None


def extras(c: Config, run_dir: Path) -> dict[str, Any]:
    run = runlog.load(run_dir)
    ev = run.events
    out: dict[str, Any] = {}
    followers = range(1, run.n)
    if c.exp == "P3":
        t0 = runlog.conf_float(run.conf, "v2v.blackout_start_s")
        t1 = t0 + runlog.conf_float(run.conf, "v2v.blackout_dur_s")
        to_acc, back = [], []
        for i in followers:
            a = _first(ev, i, "mode_ACC", t0)
            b = _first(ev, i, "mode_CACC", t1)
            to_acc.append(None if a is None else a - t0)
            back.append(None if b is None else b - t1)
        out["to_acc_s"] = to_acc
        out["back_to_cacc_s"] = back
        out["to_acc_max_s"] = max((x for x in to_acc if x is not None), default=None)
        out["back_to_cacc_max_s"] = max((x for x in back if x is not None), default=None)
    if c.exp == "P4":
        out.update(_window(run, 25.0, 45.0))
    if c.exp == "P5":
        tk = kill_time(run_dir)
        out["kill_t_s"] = tk
        if tk is not None and "truck" in c.name:
            i = int(c.name[-1])
            dm = _first(ev, i, "deadman_gone", tk - 0.5)
            res = _first(ev, i, "ctrl_resume", tk)
            out["deadman_after_kill_ms"] = None if dm is None else (dm - tk) * 1e3
            out["control_back_after_kill_ms"] = None if res is None else (res - tk) * 1e3
        if tk is not None and "pred" in c.name:
            out["on_fallback_ms"] = _fallback_ms(run, tk)
        if tk is not None and "v2v" in c.name:
            out.update(_beacon_gap(run, tk))
            to_acc = [_first(ev, i, "mode_ACC", tk) for i in followers]
            out["to_acc_s"] = [None if a is None else a - tk for a in to_acc]
            back = [_first(ev, i, "mode_CACC", a) if a is not None else None
                    for i, a in zip(followers, to_acc, strict=True)]
            out["back_to_cacc_after_kill_s"] = [None if b is None else b - tk for b in back]
        out.update(_window(run, 29.0, 40.0))
    return out


def _window(run: runlog.Run, t0: float, t1: float) -> dict[str, Any]:
    """What the followers' supervisors saw in a time window."""
    out: dict[str, Any] = {"window_s": [t0, t1]}
    ctrl_age, beacon_age, modes = [], [], set()
    for i in range(1, run.n):
        tr = run.trucks.get(i)
        if tr is None or not tr.size:
            continue
        m = (tr["t_s"] >= t0) & (tr["t_s"] <= t1)
        if m.any():
            ctrl_age.append(float(tr["ctrl_age_s"][m].max()))
            ba = tr["beacon_age_s"][m]
            beacon_age.append(float(ba.max()) if ba.size else None)
            modes |= {runlog.MODES[int(x)] for x in np.unique(tr["mode"][m])
                      if 0 <= int(x) < len(runlog.MODES)}
    out["window_ctrl_age_max_ms"] = max(ctrl_age) * 1e3 if ctrl_age else None
    out["window_beacon_age_max_ms"] = (max(b for b in beacon_age if b is not None) * 1e3
                                       if any(b is not None for b in beacon_age) else None)
    out["window_modes"] = sorted(modes)
    if run.v2v is not None:
        v = run.v2v
        m = (v["t_s"] >= t0) & (v["t_s"] <= t1) & (v["recipient"] == v["sender"] + 1)
        fate = v["fate"][m].astype(int)
        out["window_delivered_share"] = (float(np.count_nonzero(fate == 1) / fate.size)
                                         if fate.size else 0.0)
    return out


def _fallback_ms(run: runlog.Run, tk: float) -> float | None:
    """Longest stretch after the kill in which a follower in CACC did not use the
    learned predictor."""
    mlp = runlog.FF_NAMES.index("mlp")
    worst = None
    for i in range(1, run.n):
        tr = run.trucks.get(i)
        if tr is None or not tr.size:
            continue
        m = (tr["t_s"] >= tk) & (tr["mode"] == runlog.MODES.index("CACC"))
        t, src = tr["t_s"][m], tr["ff_src"][m].astype(int)
        off = np.flatnonzero(src != mlp)
        if not off.size:
            continue
        back = np.flatnonzero((src == mlp) & (t > t[off[0]]))
        dur = (t[back[0]] if back.size else t[-1]) - t[off[0]]
        worst = dur if worst is None else max(worst, dur)
    return None if worst is None else worst * 1e3


def _beacon_gap(run: runlog.Run, tk: float) -> dict[str, Any]:
    if run.v2v is None:
        return {}
    v = run.v2v
    t = np.sort(v["t_s"][(v["fate"].astype(int) == 1) & (v["t_s"] >= tk - 1.0)])
    if t.size < 2:
        return {"beacon_gap_ms": None}
    return {"beacon_gap_ms": float(np.diff(t).max()) * 1e3}


# ---- running ------------------------------------------------------------------------

def wait_if_paused() -> None:
    said = False
    while PAUSE.exists():
        if not said:
            print(f"paused ({PAUSE} exists)", flush=True)
            said = True
        time.sleep(5)
    if said:
        print("resumed", flush=True)
    said = False
    while os.getloadavg()[0] > MAX_LOAD:
        if not said:
            print(f"waiting: host load {os.getloadavg()[0]:.1f} > {MAX_LOAD:g}", flush=True)
            said = True
        time.sleep(10)
    if said:
        print(f"host load {os.getloadavg()[0]:.1f}: going on", flush=True)


def run_one(c: Config, name: str, seed: int, target: str, out_root: Path) -> dict[str, Any]:
    ov = {**c.overrides, "run.seed": seed}
    meta = {"experiment": c.exp, "config": c.name, "seed": seed}
    if c.note:
        meta["note"] = c.note
    if target == "qnx":
        wait_if_paused()
        return qnx.run(name, ov, faults=c.qnx_faults, out_root=out_root / "qnx", meta=meta)
    return refsim.run(name, ov, out_root=out_root / "refsim", meta=meta)


def terminations(run_dir: Path) -> list[tuple[str, int]]:
    """Components that slm saw die during the run (guest.log), with the signal."""
    p = run_dir / "guest.log"
    if not p.exists():
        return []
    return [(m.group(1), int(m.group(2))) for m in re.finditer(
        r"Component '([^']+)' \(pid \d+\) terminated by uncaught signal (\d+)",
        p.read_text(errors="replace"))]


def summary_row(c: Config, name: str, seed: int, run_dir: Path) -> dict[str, Any]:
    row: dict[str, Any] = {"run": name, "config": c.name, "seed": seed}
    m = json.loads((run_dir / "metrics.json").read_text())
    row.update(m["summary"])
    run = runlog.load(run_dir)
    for k in ("late_wakeups", "max_late_ms", "log_dropped"):
        if k in run.health:
            row[k] = run.health[k]
    row.update(extras(c, run_dir))
    rec = run_dir / "run.yaml"
    if rec.exists():
        import yaml

        info = yaml.safe_load(rec.read_text()) or {}
        for k in ("host_load_start", "host_load_end"):
            if k in info:
                row[k] = info[k]
    flags = []
    if run.health.get("log_dropped", 0) > 0:
        flags.append("log_dropped")
    if run.health.get("max_late_ms", 0) > 20:
        flags.append("host_stall")
    if not any(e["event"] == "all_connected" for e in run.events):
        flags.append("not_all_connected")
    # a SIGKILL of the component a P5 run kills is the experiment; anything else is not
    killed = {"p5_kill_truck2": "truck2", "p5_kill_pred": "predictor",
              "p5_kill_v2v": "v2vlink"}.get(c.name)
    row["terminations"] = [f"{comp}:{sig}" for comp, sig in terminations(run_dir)]
    for comp, sig in terminations(run_dir):
        if not (comp == killed and sig == 9):
            flags.append(f"crash:{comp}:{sig}")
    row["flags"] = " ".join(flags)
    return row


def write_summary(exp: str, target: str, out_root: Path) -> Path:
    rows = []
    for c in configs(exp):
        if target == "refsim" and not c.sim:
            continue
        for name, seed in runs_of(c):
            d = out_root / target / name
            if (d / "metrics.json").exists():
                rows.append(summary_row(c, name, seed, d))
    SUMMARY.mkdir(parents=True, exist_ok=True)
    base = SUMMARY / f"{exp.lower()}_{target}"
    base.with_suffix(".json").write_text(json.dumps(rows, indent=1, default=float))
    keys: list[str] = []
    for r in rows:
        keys += [k for k in r if k not in keys and not isinstance(r[k], (list, dict))]
    with open(base.with_suffix(".csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=keys, extrasaction="ignore")
        w.writeheader()
        for r in rows:
            w.writerow({k: _cell(r.get(k)) for k in keys})
    return base.with_suffix(".csv")


def _cell(v: Any) -> Any:
    if isinstance(v, float):
        return f"{v:.4g}"
    return v


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["list", "run", "summary"])
    ap.add_argument("exp", nargs="?", default="all")
    ap.add_argument("--target", choices=["qnx", "refsim"], default="qnx")
    ap.add_argument("--only", action="append", default=[],
                    help="run only these configurations or runs (repeatable)")
    ap.add_argument("--skip-done", action="store_true", help="skip runs that have metrics")
    ap.add_argument("--out", type=Path, default=RUNS)
    args = ap.parse_args(argv)
    cs = configs(args.exp)
    if args.cmd == "list":
        for c in cs:
            for name, _ in runs_of(c):
                print(f"{c.exp}  {name:28s} {c.overrides} {c.qnx_faults if c.qnx_faults else ''}")
        return 0
    if args.cmd == "run":
        for c in cs:
            if args.target == "refsim" and not c.sim:
                continue
            for name, seed in runs_of(c):
                if args.only and c.name not in args.only and name not in args.only:
                    continue
                d = args.out / args.target / name
                if args.skip_done and (d / "metrics.json").exists():
                    continue
                t0 = time.time()
                try:
                    m = run_one(c, name, seed, args.target, args.out)
                except Exception as e:  # noqa: BLE001 - report and go on with the batch
                    print(f"{name}: FAILED {e}", flush=True)
                    continue
                s = m["summary"]
                keys = ("collisions", "min_gap_m", "min_true_margin_m", "max_unbraked_ms",
                        "sup_brake_events", "cacc_share", "l2_gain_max")
                print(f"{name} ({time.time() - t0:.0f} s): "
                      + ", ".join(metrics._fmt(k, s.get(k)) for k in keys), flush=True)
    print(f"summary: {write_summary(args.exp, args.target, args.out)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
