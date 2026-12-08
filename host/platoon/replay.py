"""Replay a recorded run as video frames: the road seen from above, and the gaps.

    python -m platoon.replay RUN_DIR OUT_DIR [--t0 26] [--t1 40] [--fps 24]
                             [--title TEXT] [--caption T:TEXT] [--bottom PX]
                             [--slow T0:T1:SPEED] [--term] [--encode OUT.mp4]
                             [--ffmpeg PATH]

Draws one PNG per frame (1920x1080) from the run's logs: every truck at its logged
position, coloured by what drives it (supervisor mode, or the world's dead-man
braking), the gaps and speeds, the run's events as captions, and the gaps over time
with a cursor. --bottom leaves a blank band of that many pixels at the bottom (for
subtitles). --slow plays scenario time T0..T1 at SPEED (0.04 = 25 times slower) and
says so on the frames. --term adds a panel with what the run's fault lines printed on
the guest (faultN.log, see platoon.qnx), each output line shown from the scenario time
it names. --encode joins the frames with ffmpeg (H.264). This is a replay of logged
data, not a screen recording, and the frames say so.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

import matplotlib
import yaml

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
from matplotlib.patches import FancyBboxPatch, Patch  # noqa: E402

from . import figures, runlog  # noqa: E402
from .figures import INK, INK2, MODE_COLOR, SLOT  # noqa: E402

EVENT_TEXT = {
    "deadman_gone": "truck {i}: process gone, the world brakes it (dead-man)",
    "deadman_watchdog": "truck {i}: no command for 0.1 s, the world brakes it (dead-man)",
    "ctrl_resume": "truck {i}: back under its own supervisor",
    "collision": "truck {i}: COLLISION",
    "mode_ACC": "truck {i}: beacons stale, radar-only (ACC)",
    "mode_CACC": "truck {i}: beacons fresh again, CACC",
    "mode_FALLBACK": "truck {i}: controller silent, supervisor's own law",
    "mode_EMERGENCY": "truck {i}: radar silent, emergency braking",
}


def _state_series(run: runlog.Run) -> dict[int, tuple[np.ndarray, list[str]]]:
    return {i: figures._states(run, i) for i in range(1, run.n)}


def _events(run: runlog.Run, extra: list[tuple[float, str]]) -> list[tuple[float, str]]:
    out = list(extra)
    for e in run.events:
        fmt = EVENT_TEXT.get(e["event"])
        if fmt and e["t"] > -100:
            out.append((float(e["t"]), fmt.format(i=e["truck"])))
    return sorted(out)


def frame_times(t0: float, t1: float, fps: int,
                slow: tuple[float, float, float] | None = None) -> list[tuple[float, float]]:
    """Scenario time of each frame, with the speed it is played at."""
    out, t = [], t0
    while t < t1 - 1e-9:
        speed = slow[2] if slow and slow[0] <= t < slow[1] else 1.0
        out.append((t, speed))
        t += speed / fps
    return out


# the scenario time a line of platoonctl's output names: "t   30.001 s  truck 2 ..."
# (watch) or "... at scenario time 30.0002 s" (kill)
TERM_TIME = re.compile(r"^t\s+(-?[0-9.]+) s\b|scenario time (-?[0-9.]+) s\b")


def read_term(run_dir: Path) -> tuple[list[str], list[tuple[float, str]]]:
    """The run's fault command lines, and the lines they printed on the guest with the
    scenario time each names (lines that name none are left out)."""
    info = yaml.safe_load((run_dir / "run.yaml").read_text())
    cmds = list(info.get("faults") or [])
    out: list[tuple[float, str]] = []
    for n in range(1, len(cmds) + 1):
        p = run_dir / f"fault{n}.log"
        for ln in p.read_text().splitlines() if p.exists() else []:
            m = TERM_TIME.search(ln)
            if m:
                out.append((float(m.group(1) or m.group(2)), ln.rstrip()))
    return cmds, sorted(out, key=lambda x: x[0])


def _term_panel(fig, rect: tuple[float, float, float, float], cmds: list[str],
                lines: list[tuple[float, str]], t: float) -> None:
    ax = fig.add_axes(rect)
    ax.axis("off")
    ax.add_patch(FancyBboxPatch((0, 0), 1, 1, boxstyle="round,pad=0,rounding_size=0.02",
                                transform=ax.transAxes, fc="#f4f4f4", ec="none"))
    ax.text(0.02, 0.95, "printed on the guest (fault lines run as root in /data/platoon)",
            transform=ax.transAxes, fontsize=12, color=INK2, va="top")
    y = 0.95 - 0.085
    for c in cmds:
        ax.text(0.02, y, f"# {c}", transform=ax.transAxes, fontsize=11, color=INK2,
                va="top", family="monospace")
        y -= 0.075
    shown = [txt for (te, txt) in lines if te <= t]
    room = max(1, int((y - 0.02) / 0.075))
    for q, txt in enumerate(shown[-room:]):
        ax.text(0.02, y - 0.075 * q, txt, transform=ax.transAxes, fontsize=11,
                color=INK, va="top", family="monospace")


def render(run_dir: Path, out_dir: Path, t0: float, t1: float, fps: int, title: str,
           captions: list[tuple[float, str]] | None = None, bottom_px: int = 0,
           slow: tuple[float, float, float] | None = None, term: bool = False) -> int:
    run = runlog.load(run_dir)
    cmds, term_lines = read_term(run_dir) if term else ([], [])
    out_dir.mkdir(parents=True, exist_ok=True)
    for old in out_dir.glob("f*.png"):
        old.unlink()
    w = {i: run.truck_world(i) for i in range(run.n)}
    true = {i: figures._true(run, i) for i in range(1, run.n)}
    states = _state_series(run)
    lengths = [runlog.conf_float(run.conf, "truck.length_m", i) for i in range(run.n)]
    lead_u = w[0]["u_mps2"]
    events = _events(run, captions or [])
    times = frame_times(t0, t1, fps, slow)
    win = (true[1]["t"] >= t0 - 5) & (true[1]["t"] <= t1)
    gmax = max(float(true[i]["gap"][win].max()) for i in true) * 1.1
    # one scale for the whole clip: the longest the platoon gets in it
    last = run.n - 1
    m0 = (w[0]["t_s"] >= t0) & (w[0]["t_s"] <= t1)
    n = min(len(w[0]), len(w[last]))
    extent = float(np.max((w[0]["s_m"][:n] - w[last]["s_m"][:n])[m0[:n]])) + lengths[last]
    x_lo = -(extent + 10.0)
    plt.rcParams["savefig.bbox"] = "standard"
    b = bottom_px / 1080.0

    fig = plt.figure(figsize=(19.2, 10.8), dpi=100)
    for k, (t, speed) in enumerate(times):
        fig.clf()
        j = {i: min(int(np.searchsorted(w[i]["t_s"], t)), len(w[i]) - 1) for i in w}
        lead_s = float(w[0]["s_m"][j[0]])
        fig.text(0.03, 0.955, title, fontsize=26, color=INK)
        fig.text(0.03, 0.925, "Replay of a recorded run on the QNX 8.0 guest (simulated "
                 f"trucks) · not a screen recording · run {run_dir.name}", fontsize=14,
                 color=INK2)
        if speed < 1.0:
            fig.text(0.97, 0.915, f"slowed down {1 / speed:.0f} times", fontsize=16,
                     color=INK, ha="right", weight="bold")
        fig.text(0.97, 0.955, f"t = {t:6.3f} s" if speed < 1.0 else f"t = {t:5.1f} s",
                 fontsize=26, color=INK, ha="right",
                 family="monospace")
        # the road, in the lead's frame
        ax = fig.add_axes((0.03, 0.56, 0.94, 0.32))
        ax.set_xlim(x_lo, 12)
        ax.set_ylim(-1.0, 3.2)
        ax.axis("off")
        ax.axhspan(-0.2, 1.2, color="#f1f1f1", lw=0, zorder=0)
        for x in np.arange(x_lo - 10, 20, 10.0) - (lead_s % 10.0):
            ax.plot([x, x + 4], [-0.12, -0.12], color="#d0d0d0", lw=2, zorder=1)
            ax.plot([x, x + 4], [1.12, 1.12], color="#d0d0d0", lw=2, zorder=1)
        prev_rear = None
        for i in range(run.n):
            s = float(w[i]["s_m"][j[i]]) - lead_s
            if i == 0:
                color, label = "#4d4d4d", "lead"
            else:
                tt, st = states[i]
                q = min(int(np.searchsorted(tt, t)), len(st) - 1)
                color, label = MODE_COLOR.get(st[q], "#d9d9d9"), st[q]
            ax.add_patch(FancyBboxPatch((s - lengths[i], 0.05), lengths[i], 0.9,
                                        boxstyle="round,pad=0,rounding_size=0.6",
                                        fc=color, ec="none", zorder=3))
            ax.text(s - lengths[i] / 2, 0.5, f"{i}" if i else "L", color="white",
                    ha="center", va="center", fontsize=20, weight="bold", zorder=4)
            ax.text(s - lengths[i] / 2, 1.35, f"{float(w[i]['v_mps'][j[i]]) * 3.6:4.0f} km/h",
                    ha="center", fontsize=14, color=INK)
            ax.text(s - lengths[i] / 2, 1.8, label, ha="center", fontsize=12, color=INK2)
            if prev_rear is not None:
                gap = prev_rear - s
                ax.annotate("", (s, -0.45), (prev_rear, -0.45),
                            arrowprops={"arrowstyle": "<->", "color": INK2, "lw": 1.2})
                ax.text((s + prev_rear) / 2, -0.85, f"{gap:4.1f} m", ha="center",
                        fontsize=15, color=INK)
            prev_rear = s - lengths[i]
        u = float(lead_u[j[0]])
        ax.text(10, 2.7, f"lead's driver: {u:+.1f} m/s²", ha="right", fontsize=15,
                color=INK)
        recent = [txt for (te, txt) in events if te <= t and t - te < 4.0]
        for q, txt in enumerate(reversed(recent[-3:])):
            ax.text(x_lo + 1, 3.0 - 0.34 * q, txt, fontsize=14,
                    color=INK if q == 0 else INK2)
        # gaps over time
        ax2 = fig.add_axes((0.06, 0.08 + b, 0.5 if term else 0.6, 0.38 - b))
        for i in range(1, run.n):
            d = true[i]
            m = (d["t"] >= t0 - 5) & (d["t"] <= t1)
            ax2.plot(d["t"][m], d["gap"][m], color=SLOT[i - 1], lw=2.5, alpha=0.25)
            m2 = m & (d["t"] <= t)
            ax2.plot(d["t"][m2], d["gap"][m2], color=SLOT[i - 1], lw=2.5, label=f"truck {i}")
        ax2.axvline(t, color=INK2, lw=1)
        ax2.axhline(2.0, color="#c2c2c2", lw=1)
        ax2.text(t0 - 4.9, 2.0 + gmax * 0.012, "d_min 2 m", ha="left", va="bottom",
                 fontsize=12, color=INK2)
        ax2.set_xlim(t0 - 5, t1)
        ax2.set_ylim(0, gmax)
        ax2.set_xlabel("scenario time, s", fontsize=13)
        ax2.set_ylabel("gap to the truck ahead, m", fontsize=13)
        ax2.tick_params(labelsize=12)
        ax2.legend(loc="lower left", bbox_to_anchor=(0.0, 1.0), fontsize=12, ncol=3,
                   borderaxespad=0.2)
        # legend of the colours
        handles = [Patch(color=MODE_COLOR[m], label=m)
                   for m in ("CACC", "ACC", "FALLBACK", "EMERGENCY", "dead-man")]
        if term:
            fig.legend(handles=handles, loc="upper left", bbox_to_anchor=(0.6, 0.5),
                       fontsize=13, ncol=3, title="what drives each follower",
                       title_fontsize=13)
            _term_panel(fig, (0.6, b + 0.02, 0.37, 0.37 - b), cmds, term_lines, t)
        else:
            fig.legend(handles=handles, loc="lower left",
                       bbox_to_anchor=(0.7, max(0.3, b + 0.12)), fontsize=14,
                       title="what drives each follower", title_fontsize=14)
        fig.savefig(out_dir / f"f{k:05d}.png", facecolor="white", dpi=100)
    plt.close(fig)
    return len(times)


def encode(frames: Path, fps: int, out: Path, ffmpeg: str) -> None:
    subprocess.run([ffmpeg, "-y", "-loglevel", "error", "-framerate", str(fps), "-i",
                    "f%05d.png", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "20",
                    str(out.resolve().name)], cwd=frames, check=True)
    (frames / out.name).replace(out)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run_dir", type=Path)
    ap.add_argument("out_dir", type=Path)
    ap.add_argument("--t0", type=float, default=26.0)
    ap.add_argument("--t1", type=float, default=40.0)
    ap.add_argument("--fps", type=int, default=24)
    ap.add_argument("--title", default="")
    ap.add_argument("--caption", action="append", default=[], metavar="T:TEXT")
    ap.add_argument("--bottom", type=int, default=0, metavar="PX")
    ap.add_argument("--slow", metavar="T0:T1:SPEED")
    ap.add_argument("--term", action="store_true")
    ap.add_argument("--encode", type=Path)
    ap.add_argument("--ffmpeg", default="ffmpeg")
    args = ap.parse_args(argv)
    caps: list[tuple[float, str]] = []
    for c in args.caption:
        t, _, txt = c.partition(":")
        caps.append((float(t), txt))
    slow = tuple(float(v) for v in args.slow.split(":")) if args.slow else None
    n = render(args.run_dir, args.out_dir, args.t0, args.t1, args.fps,
               args.title or args.run_dir.name, caps, args.bottom, slow, args.term)
    print(f"{n} frames in {args.out_dir}")
    if args.encode:
        encode(args.out_dir, args.fps, args.encode, args.ffmpeg)
        print(args.encode)
    return 0


if __name__ == "__main__":
    sys.exit(main())
