"""Metrics of one run, computed from its logs.

All metrics are Platoon's own: distances, modes, supervisor actions, beacon ages.
Nothing here measures the operating system.

Window: the scenario, t in [0, run.duration_s], unless noted.

    python -m platoon.metrics <run_dir> [...]     prints and writes metrics.json
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

import numpy as np

from . import runlog
from .runlog import Run, conf_float


def safe_distance(v_f: np.ndarray, a_f: np.ndarray, v_p: np.ndarray, t_r: float,
                  b_self: float, b_pred: float, d_min: float) -> np.ndarray:
    """Same formula as core/supervisor.c pl_safe_distance (tested against it)."""
    v_f = np.asarray(v_f, dtype=float)
    a_f = np.asarray(a_f, dtype=float)
    v_p = np.maximum(np.asarray(v_p, dtype=float), 0.0)
    v_r = v_f + a_f * t_r
    with np.errstate(divide="ignore", invalid="ignore"):
        stop_in_tr = np.where(a_f < 0, v_f * v_f / (-2.0 * np.where(a_f < 0, a_f, -1.0)), 0.0)
    d_f = np.where(v_r <= 0.0, stop_in_tr,
                   v_f * t_r + 0.5 * a_f * t_r * t_r + v_r * v_r / (2.0 * b_self))
    d = d_f - v_p * v_p / (2.0 * b_pred)
    return np.maximum(d, 0.0) + d_min


def _episodes(mask: np.ndarray) -> int:
    if mask.size == 0:
        return 0
    m = mask.astype(int)
    return int(m[0] + np.count_nonzero(np.diff(m) == 1))


def _violation_episodes(run: Run, i: int, t: np.ndarray, margin: np.ndarray,
                        dt: float) -> dict[str, Any]:
    """Episodes of true margin < 0 and how long each went without full braking.

    d_safe is the distance needed at the moment the danger begins, and its response
    time t_r includes the time the supervisor needs to notice (one radar period plus
    one supervisor period). The true gap may therefore be below d_safe for that long
    before the brake override starts. What must not happen is a longer stretch below
    d_safe without it. For each episode: time from its start to the first supervisor
    row with the brake override (0 if it was already braking), or the episode's
    length if it ended before any.
    """
    neg = margin < 0.0
    out: dict[str, Any] = {"violation_episodes": 0, "max_unbraked_ms": 0.0}
    if not neg.any():
        return out
    tr = run.trucks.get(i)
    starts = np.flatnonzero(neg & ~np.r_[False, neg[:-1]])
    worst = 0.0
    for s in starts:
        e = s
        while e + 1 < neg.size and neg[e + 1]:
            e += 1
        t0, t1 = float(t[s]), float(t[e]) + dt
        unbraked = t1 - t0
        if tr is not None and tr.size:
            brake = (tr["cause"].astype(int) & runlog.CAUSE_GAP_BRAKE) > 0
            # the supervisor row in effect at t0 (the last one at or before it)
            k = int(np.searchsorted(tr["t_s"], t0 + 1e-9)) - 1
            if k >= 0 and brake[k]:
                unbraked = 0.0
            else:
                after = np.flatnonzero(brake & (tr["t_s"] > t0) & (tr["t_s"] <= t1))
                if after.size:
                    unbraked = float(tr["t_s"][after[0]]) - t0
        worst = max(worst, unbraked)
    out["violation_episodes"] = int(starts.size)
    out["max_unbraked_ms"] = worst * 1e3
    return out


def truck_metrics(run: Run, i: int, t0: float, t1: float) -> dict[str, Any]:
    c = run.conf
    w = run.truck_world(i)
    wp = run.truck_world(i - 1)
    win = (w["t_s"] >= t0) & (w["t_s"] <= t1)
    n = min(len(w), len(wp))
    w, wp = w[:n], wp[:n]
    win = win[:n]
    out: dict[str, Any] = {}
    gap = w["gap_m"][win]
    v = w["v_mps"][win]
    out["min_gap_m"] = float(gap.min()) if gap.size else None
    moving = v > 5.0
    out["mean_time_gap_s"] = float(np.mean(gap[moving] / v[moving])) if moving.any() else None
    out["min_time_gap_s"] = float(np.min(gap[moving] / v[moving])) if moving.any() else None
    out["peak_decel_mps2"] = float(-w["a_mps2"][win].min()) if win.any() else None
    out["collided"] = int(w["collided"].max()) if len(w) else 0

    # true safety margin: the supervisor's formula with true speeds and accelerations
    t_r = conf_float(c, "sup.t_r_s")
    d_min = conf_float(c, "sup.d_min_m")
    b_self = -conf_float(c, "truck.a_min", i)
    b_pred = -conf_float(c, "truck.a_min", i - 1)
    dsafe = safe_distance(w["v_mps"][win], w["a_mps2"][win], wp["v_mps"][win], t_r, b_self,
                          b_pred, d_min)
    margin = gap - dsafe
    dt = float(conf_float(c, "world.log_period_s"))
    out["min_true_margin_m"] = float(margin.min()) if margin.size else None
    out["true_violation_s"] = float(np.count_nonzero(margin < 0.0) * dt)
    out.update(_violation_episodes(run, i, w["t_s"][win], margin, dt))

    # deviations of the command source (dead-man)
    src = w["src"][win].astype(int)
    out["deadman_s"] = float(np.count_nonzero((src == 2) | (src == 3)) * dt)

    tr = run.trucks.get(i)
    if tr is not None:
        twin = (tr["t_s"] >= t0) & (tr["t_s"] <= t1)
        t = tr[twin]
        sdt = conf_float(c, "sup.period_s")
        cause = t["cause"].astype(int)
        brake = (cause & runlog.CAUSE_GAP_BRAKE) > 0
        hold = (cause & runlog.CAUSE_GAP_HOLD) > 0
        out["sup_brake_events"] = _episodes(brake)
        out["sup_brake_s"] = float(np.count_nonzero(brake) * sdt)
        out["sup_hold_s"] = float(np.count_nonzero(hold) * sdt)
        modes = t["mode"].astype(int)
        for k, name in enumerate(runlog.MODES[:5]):
            if k == 0:
                continue
            out[f"mode_{name.lower()}_s"] = float(np.count_nonzero(modes == k) * sdt)
        out["min_sup_margin_m"] = float(t["margin_m"].min()) if t.size else None
        age = t["beacon_age_s"]
        age = age[age >= 0]
        out["beacon_age_p50_ms"] = float(np.median(age) * 1e3) if age.size else None
        out["beacon_age_p95_ms"] = float(np.percentile(age, 95) * 1e3) if age.size else None
        cacc = modes == 1
        ffs = t["ff_src"].astype(int)
        if cacc.any():
            for k, name in enumerate(runlog.FF_NAMES):
                share = float(np.count_nonzero(cacc & (ffs == k)) / np.count_nonzero(cacc))
                if share > 0:
                    out[f"ff_{name}_share"] = share
        out["pred_timeouts"] = int(tr["pred_timeouts"].max()) if tr.size else 0
        out["sensor_fail"] = int(tr["sensor_fail"].max()) if tr.size else 0
        out["ticks"] = int(t.size)
    return out


def string_gain(run: Run, t0: float, t1: float) -> dict[str, Any]:
    """L2 norm of the acceleration of truck i over that of truck i-1 (Ploeg's
    definition, eq. (11), applied to this drive cycle). Above 1: amplified."""
    gains = []
    peaks = []
    for i in range(run.n):
        w = run.truck_world(i)
        m = (w["t_s"] >= t0) & (w["t_s"] <= t1)
        a = w["a_mps2"][m]
        peaks.append(float(np.max(np.abs(a))) if a.size else 0.0)
        gains.append(float(np.sqrt(np.sum(a * a))))
    pair = [gains[i] / gains[i - 1] if gains[i - 1] > 0 else None for i in range(1, run.n)]
    return {
        "l2_gain_pairs": pair,
        "l2_gain_max": max((g for g in pair if g is not None), default=None),
        "l2_gain_last_over_lead": gains[-1] / gains[0] if gains[0] > 0 else None,
        "peak_accel_last_over_lead": peaks[-1] / peaks[0] if peaks[0] > 0 else None,
    }


def v2v_metrics(run: Run, t0: float, t1: float) -> dict[str, Any]:
    if run.v2v is None:
        return {}
    v = run.v2v
    m = (v["t_s"] >= t0) & (v["t_s"] <= t1)
    # only the links the controllers use: sender -> sender + 1
    m &= v["recipient"] == v["sender"] + 1
    fate = v["fate"][m].astype(int)
    if fate.size == 0:
        return {}
    return {
        "beacons": int(fate.size),
        "delivered_share": float(np.count_nonzero(fate == 1) / fate.size),
        "lost_share": float(np.count_nonzero(fate == 0) / fate.size),
        "blackout_share": float(np.count_nonzero(fate == 2) / fate.size),
    }


def compute(run_dir: str | Path) -> dict[str, Any]:
    run = runlog.load(run_dir)
    dur = conf_float(run.conf, "run.duration_s")
    t0, t1 = 0.0, dur
    out: dict[str, Any] = {"run": run.path.name, "meta": run.meta}
    out["collisions"] = int(sum(int(run.truck_world(i)["collided"].max()) for i in range(1, run.n)))
    starts = run.events_named("run_start")
    out["run_started"] = bool(starts)
    out["run_ended"] = bool(run.events_named("run_end"))
    out["trucks"] = {str(i): truck_metrics(run, i, t0, t1) for i in range(1, run.n)}
    out["string"] = string_gain(run, t0, t1)
    out["v2v"] = v2v_metrics(run, t0, t1)
    tm = out["trucks"].values()

    def agg(key: str, fn: Any) -> Any:
        vals = [m[key] for m in tm if m.get(key) is not None]
        return fn(vals) if vals else None

    out["summary"] = {
        "collisions": out["collisions"],
        "min_gap_m": agg("min_gap_m", min),
        "min_time_gap_s": agg("min_time_gap_s", min),
        "mean_time_gap_s": agg("mean_time_gap_s", lambda x: float(np.mean(x))),
        "min_true_margin_m": agg("min_true_margin_m", min),
        "true_violation_s": agg("true_violation_s", sum),
        "violation_episodes": agg("violation_episodes", sum),
        "max_unbraked_ms": agg("max_unbraked_ms", max),
        "sup_brake_events": agg("sup_brake_events", sum),
        "sup_brake_s": agg("sup_brake_s", sum),
        "sup_hold_s": agg("sup_hold_s", sum),
        "cacc_share": (agg("mode_cacc_s", sum) / (dur * (run.n - 1))
                       if agg("mode_cacc_s", sum) is not None else None),
        "fallback_s": agg("mode_fallback_s", sum),
        "emergency_s": agg("mode_emergency_s", sum),
        "deadman_s": agg("deadman_s", sum),
        "peak_decel_mps2": agg("peak_decel_mps2", max),
        "l2_gain_max": out["string"]["l2_gain_max"],
        "pred_timeouts": agg("pred_timeouts", sum),
        "beacon_age_p95_ms": agg("beacon_age_p95_ms", max),
        "delivered_share": out["v2v"].get("delivered_share"),
    }
    return out


def _fmt(key: str, value: Any) -> str:
    return f"{key} {value:.3g}" if isinstance(value, float) else f"{key} {value}"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("runs", nargs="+", type=Path)
    ap.add_argument("--no-write", action="store_true")
    ap.add_argument("--full", action="store_true", help="print per-truck metrics too")
    args = ap.parse_args(argv)
    for d in args.runs:
        m = compute(d)
        if not args.no_write:
            (d / "metrics.json").write_text(json.dumps(m, indent=1, default=float))
        s = m["summary"]
        line = ", ".join(_fmt(k, v) for k, v in s.items() if v is not None)
        print(f"{d.name}: {line}")
        if args.full:
            for i, tmet in m["trucks"].items():
                print(f"  truck{i}: " + ", ".join(_fmt(k, v) for k, v in tmet.items()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
