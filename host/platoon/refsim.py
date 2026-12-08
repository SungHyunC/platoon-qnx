"""Run the host reference simulation (tests/build/refsim) for one configuration.

Development tool: the reference simulation runs the same core code as the QNX
programs in simulated time. Its numbers are for tuning and checking, not results.

    python -m platoon.refsim NAME [--set key=value ...] [--scenario standard]
                             [--fault kill:2:30:3 ...] [--out experiments/runs_dev]
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import Any

import yaml

from . import config, metrics, scenario

ROOT = config.ROOT
REFSIM = ROOT / "tests" / "build" / "refsim"
DEV_RUNS = ROOT / "experiments" / "runs_dev"


def write_inputs(run_dir: Path, overrides: dict[str, Any], scn: str, scn_seed: int,
                 guest_dir: str | None = None) -> dict[str, Any]:
    """Write platoon.conf and scenario.csv for a run. guest_dir: where the run lives on
    the guest (the conf then names guest paths)."""
    run_dir.mkdir(parents=True, exist_ok=True)
    (run_dir / "scenario.csv").write_text(scenario.to_csv(scenario.make(scn, scn_seed)))
    base = guest_dir if guest_dir is not None else str(run_dir)
    ov = dict(overrides)
    ov["run.dir"] = base
    ov["run.scenario"] = f"{base}/scenario.csv"
    cfg = config.apply_overrides(config.load(), ov)
    (run_dir / "platoon.conf").write_text(config.to_conf_text(cfg))
    return cfg


def run(name: str, overrides: dict[str, Any] | None = None, scn: str = "standard",
        scn_seed: int = 0, faults: list[str] | None = None, out_root: Path = DEV_RUNS,
        dump: Path | None = None, meta: dict[str, Any] | None = None) -> dict[str, Any]:
    overrides = dict(overrides or {})
    faults = list(faults or [])
    run_dir = out_root / name
    write_inputs(run_dir, overrides, scn, scn_seed)
    info = {"name": name, "target": "refsim", "scenario": scn, "scenario_seed": scn_seed,
            "overrides": overrides, "faults": faults}
    info.update(meta or {})
    (run_dir / "run.yaml").write_text(yaml.safe_dump(info, sort_keys=False))
    cmd = [str(REFSIM), "-q", "-c", str(run_dir / "platoon.conf"), "-o", str(run_dir)]
    for f in faults:
        cmd += ["-F", f]
    if dump is not None:
        cmd += ["-D", str(dump)]
    subprocess.run(cmd, check=True)
    m = metrics.compute(run_dir)
    (run_dir / "metrics.json").write_text(json.dumps(m, indent=1, default=float))
    return m


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("name")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE")
    ap.add_argument("--scenario", default="standard")
    ap.add_argument("--scenario-seed", type=int, default=0)
    ap.add_argument("--fault", action="append", default=[])
    ap.add_argument("--out", type=Path, default=DEV_RUNS)
    args = ap.parse_args(argv)
    ov = {}
    for item in args.set:
        k, _, v = item.partition("=")
        ov[k] = yaml.safe_load(v)
    m = run(args.name, ov, args.scenario, args.scenario_seed, args.fault, args.out)
    s = m["summary"]
    print(args.name + ": " + ", ".join(metrics._fmt(k, v) for k, v in s.items() if v is not None))
    return 0


if __name__ == "__main__":
    sys.exit(main())
