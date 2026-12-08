"""Tables (and figures) for docs/RESULTS.md from the experiment summaries.

    python -m platoon.report tables [--target qnx|refsim]
    python -m platoon.report figures [--runs DIR] [--target qnx]

tables: reads experiments/summary/p<N>_<target>.json and writes
experiments/summary/tables_<target>.md. Over the seeds of one configuration it shows
the worst case of each safety measure (most collisions, smallest gap and margin,
longest unbraked time) and the range of the others.
figures: see figures.py.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

from . import config

ROOT = config.ROOT
SUMMARY = ROOT / "experiments" / "summary"


def load(exp: str, target: str) -> list[dict[str, Any]]:
    p = SUMMARY / f"{exp}_{target}.json"
    return json.loads(p.read_text()) if p.exists() else []


def by_config(rows: list[dict[str, Any]]) -> dict[str, list[dict[str, Any]]]:
    out: dict[str, list[dict[str, Any]]] = {}
    for r in rows:
        out.setdefault(r["config"], []).append(r)
    return out


def _vals(rs: list[dict[str, Any]], k: str) -> list[float]:
    return [float(r[k]) for r in rs if r.get(k) is not None]


def fmt(x: Any, nd: int = 2) -> str:
    if x is None:
        return "-"
    if isinstance(x, float):
        if abs(x) >= 100:
            return f"{x:.0f}"
        return f"{x:.{nd}f}"
    return str(x)


def worst(rs: list[dict[str, Any]], k: str, how: str, nd: int = 2) -> str:
    v = _vals(rs, k)
    if not v:
        return "-"
    return fmt({"min": min, "max": max, "sum": sum}[how](v), nd)


def span(rs: list[dict[str, Any]], k: str, nd: int = 2) -> str:
    v = _vals(rs, k)
    if not v:
        return "-"
    lo, hi = min(v), max(v)
    return fmt(lo, nd) if fmt(lo, nd) == fmt(hi, nd) else f"{fmt(lo, nd)}-{fmt(hi, nd)}"


def flags(rs: list[dict[str, Any]]) -> str:
    f = sorted({x for r in rs for x in str(r.get("flags") or "").split()})
    return " ".join(f) if f else ""


def health(rs: list[dict[str, Any]]) -> str:
    late = _vals(rs, "max_late_ms")
    return f"{max(late):.0f}" if late else "-"


SAFETY_HEAD = ("| run | n | collisions | min gap m | min true margin m | below d_safe s "
               "| episodes | max unbraked ms | sup brakes |")
SAFETY_SEP = "|---|---|---|---|---|---|---|---|---|"


def safety_cells(rs: list[dict[str, Any]]) -> str:
    return (f"| {len(rs)} | {worst(rs, 'collisions', 'sum', 0)} "
            f"| {worst(rs, 'min_gap_m', 'min', 1)} | {worst(rs, 'min_true_margin_m', 'min')} "
            f"| {span(rs, 'true_violation_s')} | {span(rs, 'violation_episodes', 0)} "
            f"| {worst(rs, 'max_unbraked_ms', 'max', 0)} | {span(rs, 'sup_brake_events', 0)} |")


def table_p1(target: str) -> list[str]:
    rows = by_config(load("p1", target))
    out = ["### P1 Baseline", "",
           SAFETY_HEAD + " string gain | mean time gap s | CACC share | late ms | flags |",
           SAFETY_SEP + "---|---|---|---|---|"]
    for name, rs in rows.items():
        out.append(f"| `{name}` " + safety_cells(rs)
                   + f" {span(rs, 'l2_gain_max')} | {span(rs, 'mean_time_gap_s')} "
                   f"| {span(rs, 'cacc_share')} | {health(rs)} | {flags(rs)} |")
    return out


def table_p2(target: str) -> list[str]:
    rs_all = load("p2", target)
    rows = {r["config"]: r for r in rs_all}
    out = ["### P2 Link degradation", ""]
    if not rows:
        return out + ["(no runs)"]
    loss = (0, 10, 20, 30)
    for title, key, nd in (("Smallest true margin, m", "min_true_margin_m", 2),
                           ("Supervisor brake events", "sup_brake_events", 0),
                           ("Share of follower time in CACC", "cacc_share", 2),
                           ("String gain (L2, worst pair)", "l2_gain_max", 2)):
        out += [f"{title} (learned predictor; rows: delay, columns: loss):", "",
                "| delay \\ loss | " + " | ".join(f"{x} %" for x in loss) + " |",
                "|---|" + "---|" * len(loss)]
        for d in (20, 100, 200, 400):
            cells = []
            for x in loss:
                r = rows.get(f"p2_d{d:03d}_l{x:02d}")
                cells.append(fmt(r.get(key) if r else None, nd))
            out.append(f"| {d} ms | " + " | ".join(cells) + " |")
        out.append("")
    out += ["All P2 runs, safety:", "", SAFETY_HEAD + " late ms | flags |",
            SAFETY_SEP + "---|---|"]
    for name, r in rows.items():
        out.append(f"| `{name}` " + safety_cells([r]) + f" {health([r])} | {flags([r])} |")
    out += ["", "Estimators (P2 cells with the four baselines):", "",
            "| cell | estimator | min true margin m | sup brakes | string gain | CACC share |",
            "|---|---|---|---|---|---|"]
    for d, x in ((100, 0), (400, 0), (100, 30), (400, 30)):
        for ff in ("mlp", "none", "zoh", "ca", "kalman"):
            name = f"p2_d{d:03d}_l{x:02d}" + ("" if ff == "mlp" else f"_ff{ff}")
            r = rows.get(name)
            if r is None:
                continue
            out.append(f"| {d} ms, {x} % | {ff} | {fmt(r.get('min_true_margin_m'))} "
                       f"| {fmt(r.get('sup_brake_events'), 0)} | {fmt(r.get('l2_gain_max'))} "
                       f"| {fmt(r.get('cacc_share'))} |")
    return out


def table_p3(target: str) -> list[str]:
    rows = by_config(load("p3", target))
    out = ["### P3 Blackout 29.5-32.5 s", "",
           SAFETY_HEAD + " to ACC s (trucks 1-3) | back to CACC s | late ms | flags |",
           SAFETY_SEP + "---|---|---|---|"]
    for name, rs in rows.items():
        acc = " / ".join(fmt(x) for x in rs[0].get("to_acc_s", [])) if len(rs) == 1 else \
            f"max {worst(rs, 'to_acc_max_s', 'max')}"
        back = " / ".join(fmt(x) for x in rs[0].get("back_to_cacc_s", [])) if len(rs) == 1 \
            else f"max {worst(rs, 'back_to_cacc_max_s', 'max')}"
        out.append(f"| `{name}` " + safety_cells(rs) + f" {acc} | {back} | {health(rs)} "
                   f"| {flags(rs)} |")
    return out


def table_p4(target: str) -> list[str]:
    rows = by_config(load("p4", target))
    out = ["### P4 CPU load 25-45 s", "",
           SAFETY_HEAD + " modes seen | pred timeouts | fallback s | CACC share "
           "| beacons delivered | max ctrl age ms | late ms | flags |",
           SAFETY_SEP + "---|---|---|---|---|---|---|---|"]
    for name, rs in rows.items():
        modes = sorted({m for r in rs for m in r.get("window_modes", [])})
        out.append(f"| `{name}` " + safety_cells(rs)
                   + f" {', '.join(modes)} | {span(rs, 'pred_timeouts', 0)} "
                   f"| {span(rs, 'fallback_s')} | {span(rs, 'cacc_share')} "
                   f"| {span(rs, 'window_delivered_share')} "
                   f"| {worst(rs, 'window_ctrl_age_max_ms', 'max', 0)} | {health(rs)} "
                   f"| {flags(rs)} |")
    return out


def table_p5(target: str) -> list[str]:
    rows = by_config(load("p5", target))
    out = ["### P5 Process kill at 30.0 s", "",
           SAFETY_HEAD + " dead-man after kill ms | control back after kill ms "
           "| on fallback estimate ms | longest beacon gap ms | late ms | flags |",
           SAFETY_SEP + "---|---|---|---|---|---|"]
    for name, rs in rows.items():
        out.append(f"| `{name}` " + safety_cells(rs)
                   + f" {span(rs, 'deadman_after_kill_ms', 0)} "
                   f"| {span(rs, 'control_back_after_kill_ms', 0)} "
                   f"| {span(rs, 'on_fallback_ms', 0)} | {span(rs, 'beacon_gap_ms', 0)} "
                   f"| {health(rs)} | {flags(rs)} |")
    return out


BEYOND_DESIGN = ("p4_hog61",)   # SPEC section 4: observed, no target


def glance(target: str) -> list[str]:
    """The safety targets S1-S3 over every run with the supervisor on (SPEC section 4)."""
    rows = [r for e in ("p1", "p2", "p3", "p4", "p5") for r in load(e, target)]
    if not rows:
        return []
    on = [r for r in rows if not r["config"].endswith("_nosup")
          and r["config"] not in BEYOND_DESIGN]
    off = [r for r in rows if r["config"].endswith("_nosup")]
    beyond = [r for r in rows if r["config"] in BEYOND_DESIGN]
    viol = [r for r in on if (r.get("true_violation_s") or 0) > 0]
    late = sorted({r["run"] for r in rows if "host_stall" in str(r.get("flags") or "")})
    crash = sorted({r["run"] for r in rows if "crash:" in str(r.get("flags") or "")})
    out = ["### At a glance", "",
           f"Runs with the supervisor on (all experiments, without {', '.join(BEYOND_DESIGN)}):"
           f" {len(on)}.", "",
           "| target | measured over those runs | met |", "|---|---|---|",
           f"| S1 collisions = 0 | {worst(on, 'collisions', 'sum', 0)} "
           f"| {'yes' if worst(on, 'collisions', 'sum', 0) == '0' else 'no'} |",
           f"| S2 min gap >= 2.0 m | smallest {worst(on, 'min_gap_m', 'min')} m "
           f"| {'yes' if min(_vals(on, 'min_gap_m')) >= 2.0 else 'no'} |",
           f"| S3 max unbraked <= 60 ms | longest {worst(on, 'max_unbraked_ms', 'max', 0)} ms "
           f"| {'yes' if max(_vals(on, 'max_unbraked_ms')) <= 60 else 'no'} |",
           f"| (proposal) no time below d_safe | {len(viol)} of {len(on)} runs had some: "
           f"up to {worst(on, 'true_violation_s', 'max')} s in one run, smallest true margin "
           f"{worst(on, 'min_true_margin_m', 'min')} m | {'yes' if not viol else 'no'} |", ""]
    if viol:
        out += ["Runs with time below d_safe: "
                + ", ".join(f"`{r['run']}` {fmt(r['true_violation_s'])} s" for r in viol), ""]
    if off:
        out += [f"Supervisor off: {len(off)} runs, collisions in "
                f"{sum(1 for r in off if (r.get('collisions') or 0) > 0)} "
                f"({', '.join(r['run'] for r in off if (r.get('collisions') or 0) > 0)}); "
                f"smallest gap {worst(off, 'min_gap_m', 'min')} m.", ""]
    for r in beyond:
        out += [f"Beyond the design, `{r['run']}`: collisions {fmt(r.get('collisions'), 0)}, "
                f"smallest gap {fmt(r.get('min_gap_m'))} m, longest unbraked "
                f"{fmt(r.get('max_unbraked_ms'), 0)} ms, true time below d_safe "
                f"{fmt(r.get('true_violation_s'))} s.", ""]
    out += [f"Run health: {len(rows)} runs; physics wake-ups more than 20 ms late in "
            f"{len(late)} ({', '.join(late) or 'none'}); a component died unexpectedly in "
            f"{len(crash)} ({', '.join(crash) or 'none'}); latest wake-up "
            f"{worst(rows, 'max_late_ms', 'max', 1)} ms.", ""]
    return out


def tables(target: str) -> Path:
    lines = [f"<!-- generated by python -m platoon.report tables --target {target} -->", ""]
    lines += glance(target)
    for f in (table_p1, table_p2, table_p3, table_p4, table_p5):
        t = f(target)
        if len(t) > 4 or "P2" in t[0]:
            lines += t + [""]
    p = SUMMARY / f"tables_{target}.md"
    p.write_text("\n".join(lines))
    return p


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["tables", "figures"])
    ap.add_argument("--target", choices=["qnx", "refsim"], default="qnx")
    ap.add_argument("--runs", type=Path, default=ROOT / "experiments" / "runs")
    args = ap.parse_args(argv)
    if args.cmd == "tables":
        print(tables(args.target))
        return 0
    from . import figures

    for p in figures.all_figures(args.runs, args.target):
        print(p)
    return 0


if __name__ == "__main__":
    sys.exit(main())
