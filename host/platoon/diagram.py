"""The architecture diagram of the README and the video.

    python -m platoon.diagram [OUT.png]      (default docs/media/architecture.png)

Drawn from the same facts as the README's text diagram: processes, priorities,
users, devices and messages as they are in qnx/ and qnx/slm/platoon-slm.xml.
"""

from __future__ import annotations

import sys
from pathlib import Path
from typing import Any

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.patches import FancyBboxPatch  # noqa: E402

from . import config  # noqa: E402
from .figures import INK, INK2, SLOT  # noqa: E402

SAFE = SLOT[0]       # the deterministic safety path
LEARNED = SLOT[1]    # the learned predictor
EDGE = "#c2c2c2"
FRAME = "#e7e7e7"


def _box(ax: Any, x: float, y: float, w: float, h: float, edge: str = EDGE,
         lw: float = 1.2, fc: str = "white", z: float = 2) -> None:
    ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0,rounding_size=0.1",
                                fc=fc, ec=edge, lw=lw, zorder=z))


def _title(ax: Any, x: float, y: float, name: str, detail: str = "") -> None:
    t = ax.text(x, y, name, ha="left", va="top", fontsize=13, color=INK, weight="bold",
                zorder=3)
    if detail:
        ax.annotate("   " + detail, xycoords=t, xy=(1, 0), va="bottom", ha="left",
                    fontsize=11, color=INK2, zorder=3)


def _lines(ax: Any, x: float, y: float, lines: list[str], size: float = 10.5,
           step: float = 0.29) -> None:
    for k, ln in enumerate(lines):
        ax.text(x, y - step * k, ln, ha="left", va="top", fontsize=size, color=INK2, zorder=3)


def _arrow(ax: Any, a: tuple[float, float], b: tuple[float, float], color: str = INK2,
           lw: float = 1.3) -> None:
    ax.annotate("", b, a, zorder=4,
                arrowprops={"arrowstyle": "-|>", "color": color, "lw": lw, "shrinkA": 0,
                            "shrinkB": 0, "mutation_scale": 13})


def _pill(ax: Any, x: float, y: float, w: float, h: float, head: str, sub: str = "",
          edge: str = EDGE, lw: float = 1.0) -> None:
    _box(ax, x, y, w, h, edge=edge, lw=lw, fc="#fafafa")
    if sub:
        ax.text(x + 0.12, y + h - 0.1, head, ha="left", va="top", fontsize=10.5, color=INK,
                zorder=3)
        ax.text(x + 0.12, y + 0.08, sub, ha="left", va="bottom", fontsize=9.5, color=INK2,
                zorder=3)
    else:
        ax.text(x + 0.12, y + h / 2, head, ha="left", va="center", fontsize=10.5, color=INK,
                zorder=3)


def draw(out: Path) -> Path:
    fig = plt.figure(figsize=(16, 9), dpi=100)
    ax = fig.add_axes((0, 0, 1, 1))
    ax.set_xlim(0, 16)
    ax.set_ylim(0, 9)
    ax.axis("off")

    # the guest
    _box(ax, 0.15, 0.15, 15.7, 8.7, edge=FRAME, lw=1.5, fc="white", z=0)
    ax.text(0.4, 8.62, "QNX 8.0 guest  (QEMU x86_64, 4 vCPUs)", ha="left", va="top",
            fontsize=12, color=INK2)
    for k, (c, txt) in enumerate(((SAFE, "deterministic: decides what reaches the actuator"),
                                  (LEARNED, "learned: advice only, may be late or wrong"))):
        y = 8.5 - 0.27 * k
        ax.plot([9.9, 10.3], [y, y], color=c, lw=2.5)
        ax.text(10.4, y, txt, ha="left", va="center", fontsize=10.5, color=INK)

    # world
    wb = 6.7
    _box(ax, 0.5, wb, 15.0, 1.25, edge=SAFE, lw=2.0)
    _title(ax, 0.7, 7.82, "world", "SCHED_FIFO 62 · user 810 · resource manager")
    _lines(ax, 0.7, 7.42, [
        "1 kHz vehicle dynamics, radar and actuator of every truck.   "
        "/dev/platoon/<i>/sensor: read.   /dev/platoon/<i>/accel: mode 0200, owner truck i, "
        "one writer (EBUSY for the rest).",
        "Dead-man: brakes a truck the moment its actuator connection closes (io_close_ocb), "
        "or when its commands stop for 0.1 s.",
    ])

    # trucks
    top, bot = 5.75, 3.3
    _box(ax, 0.5, bot, 2.8, top - bot)
    _title(ax, 0.7, top - 0.13, "lead", "user 820")
    _lines(ax, 0.7, top - 0.55, ["no actuator device: the world", "moves the lead along the",
                                 "drive cycle; this process reads", "its sensor, sends beacons"],
           size=10)
    _pill(ax, 0.62, bot + 0.12, 2.56, 0.38, "beacons · FIFO 50 · 20 Hz")
    _arrow(ax, (2.9, wb), (2.9, top))
    xs = [3.5, 7.55, 11.6]
    w = 3.85
    for i, x in enumerate(xs, start=1):
        _box(ax, x, bot, w, top - bot)
        _title(ax, x + 0.2, top - 0.13, f"truck {i}", f"user 82{i}")
        _pill(ax, x + 0.12, 4.55, w - 0.24, 0.66, "supervisor · FIFO 60 · 100 Hz",
              "radar + safe distance only; sole writer", edge=SAFE, lw=1.8)
        _pill(ax, x + 0.12, 3.95 - 0.08, w - 0.24, 0.6, "controller · FIFO 55 · 100 Hz",
              "CACC or ACC law; only proposes")
        _pill(ax, x + 0.12, bot + 0.12, w - 0.24, 0.38, "beacons · FIFO 50 · 20 Hz · UDP")
        _arrow(ax, (x + 3.25, top), (x + 3.25, wb), SAFE)
        _arrow(ax, (x + 2.45, wb), (x + 2.45, top))
        if i == 1:
            ax.text(x + 3.33, (top + wb) / 2, "accel", fontsize=10, color=SAFE, va="center")
            ax.text(x + 2.53, (top + wb) / 2, "sensor", fontsize=10, color=INK2,
                    va="center")

    # the beacon bus to the link, with a hop where the predictor's arrow crosses it
    bus_y, hop = 2.95, 8.6
    for x in [1.9] + [x + w / 2 for x in xs]:
        ax.plot([x, x], [bot, bus_y], color=INK2, lw=1.3, zorder=1)
    ax.plot([1.9, hop - 0.12], [bus_y, bus_y], color=INK2, lw=1.3, zorder=1)
    ax.plot([hop + 0.12, xs[2] + w / 2], [bus_y, bus_y], color=INK2, lw=1.3, zorder=1)
    bt = 2.45
    _arrow(ax, (2.85, bus_y), (2.85, bt))
    ax.text(3.0, (bus_y + bt) / 2, "UDP beacons through io-sock", fontsize=10, color=INK2,
            va="center")

    # bottom row
    _box(ax, 0.5, 0.5, 4.7, bt - 0.5)
    _title(ax, 0.7, bt - 0.13, "v2vlink", "SCHED_FIFO 50 · user 830")
    _lines(ax, 0.7, bt - 0.55, ["the radio, emulated: delay, jitter,",
                                "independent or bursty loss,", "blackouts",
                                "io-sock runs at 21"])
    _box(ax, 5.45, 0.5, 5.1, bt - 0.5, edge=LEARNED, lw=2.0)
    _title(ax, 5.65, bt - 0.13, "predictor", "SCHED_SPORADIC 12, 6 over budget")
    _lines(ax, 5.65, bt - 0.55, ["learned MLP: the predecessor's intended",
                                 "acceleration from late or lost beacons",
                                 "user 840, outside the platoon group",
                                 "fixed-priority channel (no inheritance)"])
    _arrow(ax, (hop, bot), (hop, bt), LEARNED)
    ax.text(hop + 0.1, (bus_y + bt) / 2, "MsgSend from a thread of each truck;\n"
            "the controller waits at most 2 ms", fontsize=10, color=LEARNED, va="center")
    _box(ax, 10.8, 0.5, 4.7, bt - 0.5)
    _title(ax, 11.0, bt - 0.13, "slm", "System Launch and Monitor")
    _lines(ax, 11.0, bt - 0.55, ["starts world, then link and predictor,", "then the trucks",
                                 "restarts a component that dies,", "and only that one"])

    out.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(out, dpi=100, facecolor="white")
    plt.close(fig)
    return out


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    out = Path(args[0]) if args else config.ROOT / "docs" / "media" / "architecture.png"
    print(draw(out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
