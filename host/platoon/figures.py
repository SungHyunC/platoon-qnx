"""Figures for docs/RESULTS.md and the README, from the raw runs (matplotlib, PNG).

    python -m platoon.report figures [--runs DIR] [--target qnx]

DIR/<target>/<run> are the run directories written by platoon.experiments. A figure
whose runs are missing is skipped. Colours: the categorical slots below, in this fixed
order; text and axes in neutral inks.
"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
from matplotlib.colors import LinearSegmentedColormap  # noqa: E402
from matplotlib.patches import Patch  # noqa: E402

from . import config, metrics, runlog  # noqa: E402

ROOT = config.ROOT
MEDIA = ROOT / "docs" / "media"

SLOT = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2",
        "#ec4647"]
INK, INK2, GRID, AXIS, SHADE = "#191919", "#666666", "#e7e7e7", "#c2c2c2", "#f1f1f1"
BLUES = ["#cce3fd", "#9dc8f7", "#6aabf1", "#338ced", "#2370cd", "#1757ac", "#0e3d7e"]
MODE_COLOR = {"CACC": SLOT[0], "ACC": SLOT[1], "FALLBACK": SLOT[2], "EMERGENCY": SLOT[3],
              "dead-man": SLOT[4], "no log": "#d9d9d9"}

plt.rcParams.update({
    "font.family": "sans-serif", "font.size": 9, "axes.edgecolor": AXIS,
    "axes.labelcolor": INK2, "axes.titlesize": 10, "axes.titlecolor": INK,
    "axes.titleweight": "normal", "axes.titlelocation": "left", "xtick.color": INK2,
    "ytick.color": INK2, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.6,
    "axes.spines.top": False, "axes.spines.right": False, "legend.frameon": False,
    "legend.labelcolor": INK2, "lines.linewidth": 1.5, "lines.solid_capstyle": "round",
    "figure.dpi": 100, "savefig.dpi": 200, "savefig.bbox": "tight",
})


def _load(runs: Path, target: str, name: str) -> runlog.Run | None:
    d = runs / target / name
    return runlog.load(d) if (d / "world.csv").exists() else None


def _true(run: runlog.Run, i: int) -> dict[str, np.ndarray]:
    """True gap and margin of follower i (same formula as metrics.truck_metrics)."""
    c = run.conf
    w, wp = run.truck_world(i), run.truck_world(i - 1)
    n = min(len(w), len(wp))
    w, wp = w[:n], wp[:n]
    ds = metrics.safe_distance(w["v_mps"], w["a_mps2"], wp["v_mps"],
                               runlog.conf_float(c, "sup.t_r_s"),
                               -runlog.conf_float(c, "truck.a_min", i),
                               -runlog.conf_float(c, "truck.a_min", i - 1),
                               runlog.conf_float(c, "sup.d_min_m"))
    return {"t": w["t_s"], "gap": w["gap_m"], "margin": w["gap_m"] - ds, "v": w["v_mps"],
            "a": w["a_mps2"], "src": w["src"].astype(int)}


def _shade(ax: Any, t0: float, t1: float, label: str | None = None,
           where: str = "top") -> None:
    ax.axvspan(t0, t1, color=SHADE, zorder=0, lw=0)
    if label:
        y, va = (0.97, "top") if where == "top" else (0.03, "bottom")
        ax.text(t0 + 0.1, y, label, transform=ax.get_xaxis_transform(), va=va,
                ha="left", color=INK2, fontsize=8)


def _end_label(ax: Any, x: np.ndarray, y: np.ndarray, text: str, dy: float = 0.0) -> None:
    if len(x):
        ax.annotate(text, (x[-1], y[-1]), xytext=(4, dy), textcoords="offset points",
                    va="center", color=INK2, fontsize=8)


def fig_p1(runs: Path, target: str) -> Path | None:
    names = [("p1_cacc08_s1", "CACC, 0.8 s gap, supervisor on"),
             ("p1_acc08_s1", "Radar only, 0.8 s gap, supervisor on"),
             ("p1_acc08_nosup_s1", "Radar only, 0.8 s gap, supervisor off")]
    loaded = [(_load(runs, target, n), title) for n, title in names]
    if any(r is None for r, _ in loaded):
        return None
    fig, axes = plt.subplots(1, 3, figsize=(11, 3.4), sharey=True)
    t0, t1 = 26.0, 46.0
    top = 0.0
    for ax, (run, title) in zip(axes, loaded, strict=True):
        assert run is not None
        _shade(ax, 30.0, 33.0, "lead brakes hard")
        for i in range(1, run.n):
            d = _true(run, i)
            m = (d["t"] >= t0) & (d["t"] <= t1)
            ax.plot(d["t"][m], d["gap"][m], color=SLOT[i - 1], label=f"truck {i}")
            top = max(top, float(d["gap"][m].max()))
            hit = np.flatnonzero(m & (d["gap"] <= 0.0))
            if hit.size:
                k = hit[0]
                ax.plot(d["t"][k], 0.0, "o", ms=7, color=SLOT[i - 1], mec="white", mew=1.5,
                        zorder=5)
                ax.annotate("collision", (d["t"][k], 0.0), xytext=(6, 8),
                            textcoords="offset points", color=INK, fontsize=8)
        ax.axhline(2.0, color=AXIS, lw=0.8, zorder=1)
        ax.text(t0 + 0.2, 2.4, "d_min 2 m", color=INK2, fontsize=8)
        ax.set_title(title, fontsize=9.5)
        ax.set_xlim(t0, t1)
        ax.set_xlabel("scenario time, s")
    axes[0].set_ylim(0, top * 1.08)
    axes[0].set_ylabel("gap to the truck ahead, m")
    handles, labels = axes[0].get_legend_handles_labels()
    fig.legend(handles, labels, loc="upper right", ncol=3, fontsize=8,
               bbox_to_anchor=(0.99, 1.02))
    fig.suptitle("P1: the same short gap with and without V2V, with and without the "
                 "supervisor", x=0.01, ha="left", color=INK, fontsize=11, y=1.02)
    return _save(fig, f"p1_gaps_{target}.png")


def fig_p2(runs: Path, target: str) -> Path | None:
    p = ROOT / "experiments" / "summary" / f"p2_{target}.json"
    if not p.exists():
        return None
    rows = {r["config"]: r for r in json.loads(p.read_text())}
    delays, losses = (20, 100, 200, 400), (0, 10, 20, 30)

    def grid(key: str) -> np.ndarray:
        g = np.full((len(delays), len(losses)), np.nan)
        for a, d in enumerate(delays):
            for b, x in enumerate(losses):
                r = rows.get(f"p2_d{d:03d}_l{x:02d}")
                if r is not None and r.get(key) is not None:
                    g[a, b] = float(r[key])
        return g

    share, gain = grid("cacc_share"), grid("l2_gain_max")
    fig, axes = plt.subplots(1, 2, figsize=(9, 3.4))
    seq = LinearSegmentedColormap.from_list("blues", BLUES)
    div = LinearSegmentedColormap.from_list("div", ["#1757ac", "#84b9f3", "#efefef",
                                                    "#f4a3a3", "#c42b2c"])
    span = max(0.05, float(np.nanmax(np.abs(gain - 1.0)))) if np.isfinite(gain).any() else 0.2
    for ax, g, cmap, vmin, vmax, title, fmt in (
            (axes[0], share, seq, 0.0, 1.0, "Share of follower time in CACC", "{:.2f}"),
            (axes[1], gain, div, 1.0 - span, 1.0 + span,
             "String gain (above 1: disturbances grow)", "{:.2f}")):
        im = ax.imshow(g, cmap=cmap, vmin=vmin, vmax=vmax, aspect="auto")
        ax.set_xticks(range(len(losses)), [f"{x} %" for x in losses])
        ax.set_yticks(range(len(delays)), [f"{d} ms" for d in delays])
        ax.set_xlabel("beacon loss")
        if ax is axes[0]:
            ax.set_ylabel("beacon delay")
        ax.grid(False)
        for s in ax.spines.values():
            s.set_visible(False)
        ax.set_title(title, fontsize=9.5)
        for a in range(len(delays)):
            for b in range(len(losses)):
                if np.isfinite(g[a, b]):
                    rgb = im.cmap(im.norm(g[a, b]))[:3]
                    lum = 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]
                    ax.text(b, a, fmt.format(g[a, b]), ha="center", va="center", fontsize=8.5,
                            color="#ffffff" if lum < 0.5 else "#0b0b0b")
        ax.set_xticks(np.arange(-0.5, len(losses), 1), minor=True)
        ax.set_yticks(np.arange(-0.5, len(delays), 1), minor=True)
        ax.grid(which="minor", color="white", linewidth=2)
        ax.tick_params(which="minor", length=0)
    fig.suptitle("P2: the link gets worse, the platoon falls back to radar-only gaps",
                 x=0.01, ha="left", color=INK, fontsize=11)
    return _save(fig, f"p2_grid_{target}.png")


def _states(run: runlog.Run, i: int) -> tuple[np.ndarray, list[str]]:
    """What drove follower i at each world row: dead-man, or the supervisor's mode."""
    w = run.truck_world(i)
    t = w["t_s"]
    src = w["src"].astype(int)
    tr = run.trucks.get(i)
    out = []
    k = 0
    for j in range(len(t)):
        if src[j] in (2, 3):
            out.append("dead-man")
            continue
        if tr is None or not tr.size:
            out.append("no log")
            continue
        while k + 1 < len(tr) and tr["t_s"][k + 1] <= t[j]:
            k += 1
        if tr["t_s"][k] > t[j] or t[j] - tr["t_s"][k] > 0.05:
            out.append("no log")
        else:
            mode = int(tr["mode"][k])
            out.append(runlog.MODES[mode] if 0 <= mode < len(runlog.MODES) else "no log")
    return t, out


def _timeline(ax: Any, run: runlog.Run, t0: float, t1: float) -> set[str]:
    seen = set()
    for i in range(1, run.n):
        t, st = _states(run, i)
        m = (t >= t0) & (t <= t1)
        idx = np.flatnonzero(m)
        if not idx.size:
            continue
        start = idx[0]
        for j in list(idx[1:]) + [None]:
            if j is None or st[j] != st[start]:
                end = t[j] if j is not None else t[idx[-1]]
                s = st[start]
                ax.barh(i, end - t[start], left=t[start], height=0.62,
                        color=MODE_COLOR.get(s, "#d9d9d9"), lw=0)
                seen.add(s)
                if j is not None:
                    start = j
    ax.set_yticks(range(1, run.n), [f"truck {i}" for i in range(1, run.n)])
    ax.set_ylim(run.n - 0.4, 0.4)
    ax.grid(False, axis="y")
    ax.set_axisbelow(True)
    ax.set_xlim(t0, t1)
    return seen


def _mode_legend(fig: Any, seen: set[str]) -> None:
    order = [m for m in MODE_COLOR if m in seen]
    fig.legend(handles=[Patch(color=MODE_COLOR[m], label=m) for m in order], loc="upper right",
               ncol=len(order), fontsize=8, bbox_to_anchor=(0.99, 1.0))


def fig_p3(runs: Path, target: str) -> Path | None:
    run = _load(runs, target, "p3_black_s1")
    if run is None:
        return None
    t0, t1 = 27.0, 37.0
    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(8, 4.2), sharex=True,
                                   gridspec_kw={"height_ratios": [1, 1.6]})
    _shade(ax1, 29.5, 32.5)
    seen = _timeline(ax1, run, t0, t1)
    _shade(ax2, 29.5, 32.5, "no beacons 29.5-32.5 s", where="bottom")
    for i in range(1, run.n):
        d = _true(run, i)
        m = (d["t"] >= t0) & (d["t"] <= t1)
        ax2.plot(d["t"][m], d["margin"][m], color=SLOT[i - 1], label=f"truck {i}")
        _end_label(ax2, d["t"][m], d["margin"][m], f"truck {i}", dy=(i - 2) * 7)
    ax2.axhline(0.0, color=AXIS, lw=0.8)
    ax2.set_ylabel("gap - d_safe (true), m")
    ax2.set_xlabel("scenario time, s")
    ax2.legend(loc="lower left", bbox_to_anchor=(0.0, 1.0), fontsize=8, ncol=3)
    ax1.set_title("mode of each follower", fontsize=9.5)
    _mode_legend(fig, seen)
    fig.suptitle("P3: beacons stop during the hard braking", x=0.01, ha="left", color=INK,
                 fontsize=11, y=1.04)
    return _save(fig, f"p3_blackout_{target}.png")


def fig_p4(runs: Path, target: str) -> Path | None:
    cases = [("p4_hog15_s1", "load at priority 15 (above the predictor)"),
             ("p4_hog40_s1", "40 (also above io-sock)"),
             ("p4_hog58_s1", "58 (also above the controllers)"),
             ("p4_hog61_s1", "61 (also above the supervisors)")]
    loaded = [(_load(runs, target, n), t) for n, t in cases]
    loaded = [(r, t) for r, t in loaded if r is not None]
    if not loaded:
        return None
    fig, axes = plt.subplots(len(loaded), 1, figsize=(8, 1.25 * len(loaded) + 0.8),
                             sharex=True)
    axes = np.atleast_1d(axes)
    seen: set[str] = set()
    for ax, (run, title) in zip(axes, loaded, strict=True):
        _shade(ax, 25.0, 45.0)
        seen |= _timeline(ax, run, 20.0, 50.0)
        ax.set_title(title, fontsize=9)
    axes[-1].set_xlabel("scenario time, s (load from 25 to 45 s)")
    _mode_legend(fig, seen)
    fig.suptitle("P4: what each load starves", x=0.01, ha="left", color=INK, fontsize=11,
                 y=1.02)
    return _save(fig, f"p4_modes_{target}.png")


def fig_timeout(runs: Path, target: str) -> Path | None:
    """P4 at load 15, the first set (DIR/<target>_set1) against the second: how old each
    controller's latest proposal was when its supervisor looked."""
    cases = [(runs / f"{target}_set1" / "p4_hog15_s2",
              "first version: the controller's own MsgSend, 2 ms TimerTimeout"),
             (runs / target / "p4_hog15_s2",
              "fixed: a thread of its own sends, the controller waits at most 2 ms")]
    if not all((d / "world.csv").exists() for d, _ in cases):
        return None
    fig, axes = plt.subplots(1, 2, figsize=(11, 3.3), sharey=True)
    t0, t1 = 20.0, 50.0
    for ax, (d, title) in zip(axes, cases, strict=True):
        run = runlog.load(d)
        _shade(ax, 25.0, 45.0, "load at 15 on every CPU")
        stale = runlog.conf_float(run.conf, "sup.ctrl_stale_s")
        ax.axhline(stale, color=AXIS, lw=0.8, zorder=1)
        ax.text((t0 + t1) / 2, stale * 1.25, f"{stale * 1e3:.0f} ms: the supervisor takes "
                "over (FALLBACK)", ha="center", va="bottom", color=INK2, fontsize=8)
        for i in range(1, run.n):
            tr = run.trucks.get(i)
            if tr is None or not tr.size:
                continue
            m = (tr["t_s"] >= t0) & (tr["t_s"] <= t1) & (tr["ctrl_age_s"] >= 0)
            ax.plot(tr["t_s"][m], tr["ctrl_age_s"][m], color=SLOT[i - 1], label=f"truck {i}")
        ax.set_yscale("log")
        ax.set_xlim(t0, t1)
        ax.set_title(title, fontsize=9.5)
        ax.set_xlabel("scenario time, s")
    axes[0].set_ylim(1e-3, 60)
    axes[0].set_ylabel("age of the controller's proposal, s")
    handles, labels = axes[0].get_legend_handles_labels()
    fig.legend(handles, labels, loc="upper right", ncol=3, fontsize=8,
               bbox_to_anchor=(0.99, 1.03))
    fig.suptitle("P4 at load 15, seed 2: before the fix, one controller hung in its call "
                 "to the starved predictor", x=0.01, ha="left", color=INK, fontsize=11,
                 y=1.03)
    return _save(fig, f"p4_timeout_{target}.png")


def fig_p5(runs: Path, target: str) -> Path | None:
    run = _load(runs, target, "p5_kill_truck2_s1")
    if run is None:
        return None
    from .experiments import kill_time

    tk = kill_time(runs / target / "p5_kill_truck2_s1")
    t0, t1 = 29.0, 34.0
    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(8, 4.4), sharex=True)
    for i in range(1, run.n):
        d = _true(run, i)
        m = (d["t"] >= t0) & (d["t"] <= t1)
        ax1.plot(d["t"][m], d["a"][m], color=SLOT[i - 1], label=f"truck {i}")
        ax2.plot(d["t"][m], d["gap"][m], color=SLOT[i - 1], label=f"truck {i}")
    # the dead-man interval lasts tens of milliseconds: one line, and the times in words
    lines = []
    if tk is not None:
        for ax in (ax1, ax2):
            ax.axvline(tk, color=INK2, lw=0.8, zorder=1)
        lines.append(f"SIGKILL to truck 2's process at {tk:.3f} s (grey line)")
        for what, text in (("deadman_gone", "the world brakes it (dead-man) {} ms later"),
                           ("ctrl_resume", "a new truck 2 process drives {} ms after the kill")):
            te = next((e["t"] for e in run.events
                       if e["truck"] == 2 and e["event"] == what and e["t"] >= tk), None)
            if te is not None:
                lines.append(text.format(f"{(te - tk) * 1e3:.1f}"))
    if lines:
        ax2.text(0.02, 0.06, "\n".join(lines), transform=ax2.transAxes, ha="left",
                 va="bottom", fontsize=8, color=INK, linespacing=1.5,
                 bbox={"fc": "white", "ec": "none", "pad": 2})
    ax1.set_ylabel("acceleration, m/s²")
    ax2.set_ylabel("gap to the truck ahead, m")
    ax2.set_xlabel("scenario time, s")
    ax1.legend(loc="lower left", fontsize=8, ncol=3)
    fig.suptitle("P5: the middle truck's process is killed while the lead brakes hard",
                 x=0.01, ha="left", color=INK, fontsize=11)
    return _save(fig, f"p5_kill_truck2_{target}.png")


def fig_predictor() -> Path | None:
    p = ROOT / "experiments" / "summary" / "predictor_offline.json"
    if not p.exists():
        return None
    d = json.loads(p.read_text())
    bins = [k for k in d["rmse"]["zoh"] if k not in ("all", "changing")]
    labels = []
    for k in bins:
        lo, hi = (float(x) for x in k.split("-"))
        labels.append(f"{lo * 1e3:.0f}-{hi * 1e3:.0f}")
    names = [("zoh", "last value"), ("ca", "constant rate"), ("kalman", "Kalman"),
             ("mlp", "learned (CA + correction)")]
    fig, ax = plt.subplots(figsize=(7, 3.4))
    x = np.arange(len(bins))
    for k, (key, label) in enumerate(names):
        y = [d["rmse"][key][b] for b in bins]
        ax.plot(x, y, color=SLOT[k], marker="o", ms=5, mec="white", mew=1.2, label=label)
    ax.set_xticks(x, labels)
    ax.set_xlabel("age of the newest beacon, ms (test drive cycles)")
    ax.set_ylabel("RMSE, m/s²")
    ax.set_ylim(0, None)
    ax.legend(loc="upper left", fontsize=8)
    ax.set_title("Offline: error of the estimate of the predecessor's desired acceleration",
                 fontsize=9.5)
    return _save(fig, "predictor_offline.png")


def _save(fig: Any, name: str) -> Path:
    MEDIA.mkdir(parents=True, exist_ok=True)
    p = MEDIA / name
    fig.savefig(p, facecolor="white")
    plt.close(fig)
    return p


def all_figures(runs: Path, target: str) -> list[Path]:
    out = []
    for f in (fig_p1, fig_p2, fig_p3, fig_p4, fig_timeout, fig_p5):
        p = f(runs, target)
        if p is not None:
            out.append(p)
    p = fig_predictor()
    if p is not None:
        out.append(p)
    return out
