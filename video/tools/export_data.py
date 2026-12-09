"""Export what the HyperFrames scenes draw, from the recorded runs' logs.

    PYTHONPATH=<repo>/host python tools/export_data.py <repo> <runs> <vruns> <set1> <out>

<runs> holds the result runs (set 2), <vruns> the run made for the video
(video_kill_truck2), <set1> the first set (for the timeout bug); tools/export.sh fills
these in. Every number the scenes show comes from these files; the scenes compute
nothing but positions on screen.
The derived series use the repository's own code (platoon.figures, platoon.replay), so
modes, true gaps and margins are the ones the report and the old replay used.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np
from platoon import figures, replay, runlog

EVENTS = set(replay.EVENT_TEXT)


def r(x, d=3):
    """Round a number or nested lists of numbers for a compact JSON."""
    if isinstance(x, (list, tuple)):
        return [r(v, d) for v in x]
    if isinstance(x, np.ndarray):
        return [r(float(v), d) for v in x]
    if isinstance(x, (float, np.floating)):
        v = round(float(x), d)
        return 0.0 if v == 0 else v
    if isinstance(x, (np.integer,)):
        return int(x)
    return x


def changes(t: np.ndarray, vals: list, lo: float, hi: float) -> list:
    """[t, value]: the value at lo, then every change up to hi."""
    t = np.asarray(t)
    j = max(int(np.searchsorted(t, lo, side="right")) - 1, 0)
    out = [[round(lo, 3), vals[j]]]
    for k in range(j + 1, len(t)):
        if t[k] > hi:
            break
        if vals[k] != out[-1][1]:
            out.append([round(float(t[k]), 3), vals[k]])
    return out


def intervals(t: np.ndarray, on: np.ndarray, lo: float, hi: float) -> list:
    m = (t >= lo) & (t <= hi)
    t, on = t[m], on[m].astype(bool)
    out, start = [], None
    for tt, o in zip(t, on, strict=True):
        if o and start is None:
            start = float(tt)
        if not o and start is not None:
            out.append([round(start, 3), round(float(tt), 3)])
            start = None
    if start is not None:
        out.append([round(start, 3), round(float(t[-1]), 3)])
    return out


def replay_data(run_dir: Path, name: str, t0: float, t1: float, chart_t0: float,
                slow: list, title: str, term: bool = False) -> dict:
    run = runlog.load(run_dir)
    n = run.n
    w = {i: run.truck_world(i) for i in range(n)}
    k = min(len(w[i]) for i in w)
    t = w[0]["t_s"][:k]
    for i in w:  # rows of one time step share t_s
        assert np.allclose(w[i]["t_s"][:k], t, atol=1e-6), f"{run_dir}: truck {i} times"
    lo, hi = min(chart_t0, t0) - 0.05, t1 + 0.3
    m = (t >= lo) & (t <= hi)
    lead = w[0]["s_m"][:k][m]
    out: dict = {
        "name": name, "run": run_dir.name, "title": title, "t0": t0, "t1": t1,
        "chart_t0": chart_t0, "slow": slow,
        "commit": run.meta.get("commit"), "dirty": run.meta.get("dirty"),
        "lengths": [runlog.conf_float(run.conf, "truck.length_m", i) for i in range(n)],
        "t": r(t[m], 3),
        "lead_s": r(lead, 2),
        "rel": [r(w[i]["s_m"][:k][m] - lead, 3) for i in range(n)],
        "v": [r(w[i]["v_mps"][:k][m], 2) for i in range(n)],
        "a": [r(w[i]["a_mps2"][:k][m], 2) for i in range(n)],
        "u_lead": r(w[0]["u_mps2"][:k][m], 2),
    }
    gaps, dsafe, modes, brakes, beacons, lost, age = {}, {}, {}, {}, {}, {}, {}
    for i in range(1, n):
        tr = figures._true(run, i)
        mm = (tr["t"] >= lo) & (tr["t"] <= hi)
        gaps[i] = r(tr["gap"][mm], 2)
        dsafe[i] = r(tr["gap"][mm] - tr["margin"][mm], 2)
        st_t, st = figures._states(run, i)
        modes[i] = changes(st_t, st, lo, hi)
        trk = run.trucks.get(i)
        if trk is not None:
            brakes[i] = intervals(trk["t_s"], trk["cause"].astype(int) & runlog.CAUSE_GAP_BRAKE,
                                  lo, hi)
            ma = (trk["t_s"] >= lo) & (trk["t_s"] <= hi)
            age[i] = [r(trk["t_s"][ma][::2], 3), r(trk["beacon_age_s"][ma][::2], 3)]
        if run.v2v is not None:
            v = run.v2v
            sel = (v["sender"].astype(int) == i - 1) & (v["recipient"].astype(int) == i)
            # send times (the link emulator logs each beacon when the sender hands it over)
            ok = sel & (v["fate"].astype(int) == 1)
            rt = v["t_s"][ok]
            beacons[i] = r(np.sort(rt[(rt >= lo) & (rt <= hi)]), 3)
            bad = sel & (v["fate"].astype(int) != 1)
            st_ = v["t_s"][bad]
            lost[i] = r(np.sort(st_[(st_ >= lo) & (st_ <= hi)]), 3)
    out.update({"gap": gaps, "dsafe": dsafe, "mode": modes, "brake": brakes,
                "beacon": beacons, "lost": lost, "beacon_age": age})
    out["events"] = [[round(e["t"], 4), e["truck"], e["event"]] for e in run.events
                     if e["event"] in EVENTS and lo <= e["t"] <= hi]
    if term:
        cmds, lines = replay.read_term(run_dir)
        out["term"] = {"cmds": cmds, "lines": [[round(a, 4), b] for a, b in lines]}
    return out


def mode_rows(run_dir: Path, lo: float, hi: float) -> dict:
    run = runlog.load(run_dir)
    rows = {}
    for i in range(1, run.n):
        st_t, st = figures._states(run, i)
        rows[i] = changes(st_t, st, lo, hi)
    return {"run": run_dir.name, "commit": run.meta.get("commit"), "rows": rows}


def ctrl_age(run_dir: Path, lo: float, hi: float, bucket: float = 0.1) -> dict:
    """Age of each controller's latest proposal when its supervisor looked: the largest
    value in each bucket, so a spike stays visible after thinning."""
    run = runlog.load(run_dir)
    out = {}
    edges = np.arange(lo, hi + 1e-9, bucket)
    for i in range(1, run.n):
        trk = run.trucks[i]
        tt, ag = trk["t_s"], trk["ctrl_age_s"]
        mx = []
        for a, b in zip(edges[:-1], edges[1:], strict=True):
            sel = (tt >= a) & (tt < b)
            mx.append(float(ag[sel].max()) if sel.any() else None)
        out[i] = [r(edges[:-1] + bucket / 2, 3), [None if x is None else r(x, 4) for x in mx]]
    return {"run": run_dir.name, "commit": run.meta.get("commit"), "bucket_s": bucket,
            "trucks": out}


def summaries(repo: Path) -> dict:
    rows = []
    for p in ["p1", "p2", "p3", "p4", "p5"]:
        for row in json.loads((repo / f"experiments/summary/{p}_qnx.json").read_text()):
            rows.append({k: row.get(k) for k in (
                "run", "config", "seed", "collisions", "min_gap_m", "true_violation_s",
                "max_unbraked_ms", "max_late_ms", "min_true_margin_m", "cacc_share",
                "fallback_s", "emergency_s", "deadman_s",
                "l2_gain_max", "sup_brake_events", "mean_time_gap_s")})
    for row in rows:
        row["sup_off"] = "nosup" in row["run"]
        row["outside"] = row["run"].startswith("p4_hog61")
        row["within"] = not row["sup_off"] and not row["outside"]
        row["flagged"] = (row["max_late_ms"] or 0) > 20
    return {"runs": rows}


def main(argv: list[str]) -> int:
    repo, runs, vruns, set1, out = (Path(a) for a in argv[1:6])
    out.mkdir(parents=True, exist_ok=True)

    def dump(name: str, obj: dict) -> None:
        p = out / f"{name}.json"
        p.write_text(json.dumps(obj, separators=(",", ":"), allow_nan=False))
        print(f"{p.name:16s} {p.stat().st_size / 1024:7.1f} KiB")

    dump("title", replay_data(runs / "p1_cacc08_s1", "title", 14.0, 19.2, 14.0, [],
                              "Platoon"))
    dump("question", replay_data(runs / "p1_cacc08_s1", "question", 27.0, 39.0, 22.0, [],
                                 "CACC at a 0.8 s time gap: the lead brakes at 4 m/s²"))
    dump("nosup", replay_data(runs / "p1_acc08_nosup_s1", "nosup", 29.0, 41.0, 24.0, [],
                              "Radar only at 0.8 s, supervisor off"))
    dump("sup", replay_data(runs / "p1_acc08_s2", "sup", 28.0, 40.0, 23.0, [],
                            "Radar only at 0.8 s, supervisor on"))
    # slowed so each change comes with the caption that names it: 29.45-30.05 s six
    # times slower (beacons go stale, radar only), 30.05-33.7 s twice (radio back,
    # CACC again); 3.45 + 3.6 + 7.3 + 3.65 = 18 s of video
    dump("black", replay_data(runs / "p3_black_s1", "black", 26.0, 37.35, 22.5,
                              [[29.45, 30.05, round(1 / 6, 6)], [30.05, 33.7, 0.5]],
                              "Radio blackout, 29.5-32.5 s, while the lead brakes"))
    # 29.999-30.034 s 200 times slower (the kill, the dead-man, the new process),
    # 30.034-31.3 s 4 times slower (back to CACC): 2.999 + 7 + 5.064 + 8.937 = 24 s
    dump("kill", replay_data(vruns / "video_kill_truck2", "kill", 27.0, 40.237, 25.0,
                             [[29.999, 30.034, 0.005], [30.034, 31.3, 0.25]],
                             "SIGKILL to truck 2's process at 30 s", term=True))
    dump("end", replay_data(runs / "p1_cacc08_s1", "end", 56.0, 61.2, 56.0, [], ""))
    dump("p4modes", {"loads": [
        dict(mode_rows(runs / f"p4_hog{p}_s1", 20.0, 50.0), prio=p) for p in (15, 40, 58, 61)]})
    dump("p4timeout", {"first": ctrl_age(set1 / "p4_hog15_s1", 20.0, 50.0),
                       "fixed": ctrl_age(runs / "p4_hog15_s1", 20.0, 50.0),
                       "first_modes": mode_rows(set1 / "p4_hog15_s1", 20.0, 50.0),
                       "fixed_modes": mode_rows(runs / "p4_hog15_s1", 20.0, 50.0)})
    s = summaries(repo)
    # the time gaps and limits the link scene quotes, from a P2 run's own configuration
    conf = runlog.load(runs / "p2_d400_l30_s1").conf
    s["config"] = {k: runlog.conf_float(conf, k) for k in (
        "ctrl.h_cacc_s", "ctrl.h_acc_s", "sup.v2v_stale_s", "v2v.period_s")}
    dump("summary", s)
    grid = [x for x in s["runs"] if x["config"].startswith("p2_d") and x["config"].count("_") == 2]
    held = sum((x["fallback_s"] or 0) + (x["emergency_s"] or 0) + (x["deadman_s"] or 0)
               for x in grid)
    print("P2 grid cells", len(grid), "seconds in FALLBACK, EMERGENCY or dead-man", held,
          "config", s["config"])
    # the numbers the results scene says, checked against docs/RESULTS.md
    within = [x for x in s["runs"] if x["within"]]
    print("runs", len(s["runs"]), "within", len(within),
          "sup off", sum(x["sup_off"] for x in s["runs"]),
          "outside", sum(x["outside"] for x in s["runs"]))
    print("within: collisions", sum(x["collisions"] for x in within),
          "min gap", min(x["min_gap_m"] for x in within),
          "max unbraked ms", max(x["max_unbraked_ms"] for x in within),
          "with time below d_safe", sum(x["true_violation_s"] > 0 for x in within),
          "longest", max(x["true_violation_s"] for x in within),
          "deepest", min(x["min_true_margin_m"] for x in within))
    print("flagged", sum(x["flagged"] for x in s["runs"]),
          "collisions with sup off", [x["run"] for x in s["runs"] if x["collisions"]])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
