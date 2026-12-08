"""Run one experiment on the QNX guest and compute its metrics.

    python -m platoon.qnx NAME [--set key=value ...] [--scenario standard]
                          [--fault "GUEST SHELL LINE" ...] [--out experiments/runs]

The inputs are written here (platoon.conf names the guest's run directory),
scripts/qnx_run.sh runs them on the guest and copies the logs back, and the metrics are
computed here in the same way as for the reference simulation. A fault line is a shell
command line run as root in the guest's /data/platoon, for example

    bin/platoonctl wait 20 && bin/platoonctl kill 30 $(bin/platoonctl pid 2)
"""

from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

import yaml

from . import config, metrics, refsim

ROOT = config.ROOT
RUNS = ROOT / "experiments" / "runs"
GUEST_RUN = "/data/platoon/runs/latest"


def git_state() -> dict[str, Any]:
    def git(*args: str) -> str:
        r = subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)
        return r.stdout.strip()

    return {"commit": git("rev-parse", "--short", "HEAD"),
            "dirty": bool(git("status", "--porcelain", "--untracked-files=no"))}


def run(name: str, overrides: dict[str, Any] | None = None, scn: str = "standard",
        scn_seed: int = 0, faults: list[str] | None = None, out_root: Path = RUNS,
        meta: dict[str, Any] | None = None) -> dict[str, Any]:
    overrides = dict(overrides or {})
    faults = list(faults or [])
    run_dir = out_root / name
    if run_dir.exists():
        shutil.rmtree(run_dir)
    refsim.write_inputs(run_dir, overrides, scn, scn_seed, guest_dir=GUEST_RUN)
    info: dict[str, Any] = {"name": name, "target": "qnx", "scenario": scn,
                            "scenario_seed": scn_seed, "overrides": overrides,
                            "faults": faults,
                            "started": dt.datetime.now().astimezone().isoformat(
                                timespec="seconds")}
    info.update(git_state())
    info.update(meta or {})
    # the host's load average (1, 5, 15 min): other work on the host delays the guest
    info["host_load_start"] = [round(x, 2) for x in os.getloadavg()]
    cmd = ["bash", str(ROOT / "scripts" / "qnx_run.sh"), str(run_dir)]
    for f in faults:
        cmd += ["-f", f]
    r = subprocess.run(cmd, capture_output=True, text=True)
    (run_dir / "qnx_run.out").write_text(r.stdout + r.stderr)
    info["qnx_run_rc"] = r.returncode
    info["host_load_end"] = [round(x, 2) for x in os.getloadavg()]
    # the guest's copy of the inputs comes back with the logs; keep ours as the record
    (run_dir / "run.yaml").write_text(yaml.safe_dump(info, sort_keys=False))
    if r.returncode != 0:
        raise RuntimeError(f"{name}: qnx_run.sh failed:\n{r.stdout}{r.stderr}")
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
    ap.add_argument("--out", type=Path, default=RUNS)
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
