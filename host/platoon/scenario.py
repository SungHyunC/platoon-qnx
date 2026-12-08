"""Drive cycles of the lead truck: its driver's desired acceleration over time.

A scenario is a list of segments. Each segment ramps the desired acceleration to a new
value (linearly, over `ramp_s`) and then holds it for `hold_s`. The result is written
as breakpoints "t_s,u_mps2" that core/scenario.c interpolates.

    python -m platoon.scenario standard > scenario.csv
    python -m platoon.scenario random --seed 7 > scenario.csv

Named scenarios (all values are test inputs, not recorded driving):
    standard  70 s: gentle braking, gentle acceleration, one hard braking from 22 to
              12 m/s at -4 m/s^2 (the lead's limit), recovery
    stopgo    70 s: braking to a stop, standing, starting again, twice
    random    a random sequence of cruise, gentle changes and hard braking, seeded
"""

from __future__ import annotations

import argparse
import random
import sys
from dataclasses import dataclass


@dataclass
class Segment:
    hold_s: float
    u: float
    ramp_s: float = 1.0


def breakpoints(segments: list[Segment]) -> list[tuple[float, float]]:
    pts: list[tuple[float, float]] = [(0.0, 0.0)]
    t, u_prev = 0.0, 0.0
    for seg in segments:
        if seg.ramp_s > 0 and seg.u != u_prev:
            t += seg.ramp_s
            pts.append((t, seg.u))
        elif seg.u != u_prev:
            t += 0.001
            pts.append((t, seg.u))
        t += seg.hold_s
        pts.append((t, seg.u))
        u_prev = seg.u
    return pts


def lead_speed(pts: list[tuple[float, float]], v0: float, tau: float,
               dt: float = 0.01) -> list[float]:
    """Speed of the lead along the breakpoints (same first-order lag as the model)."""
    import math

    out = []
    v, a, t, k = v0, 0.0, 0.0, 0
    t_end = pts[-1][0]
    while t <= t_end:
        while k + 1 < len(pts) and pts[k + 1][0] <= t:
            k += 1
        if k + 1 < len(pts):
            (t0, u0), (t1, u1) = pts[k], pts[k + 1]
            u = u0 + (u1 - u0) * (t - t0) / (t1 - t0)
        else:
            u = pts[-1][1]
        a += (u - a) * (1 - math.exp(-dt / tau)) if tau > 0 else (u - a)
        v = max(0.0, v + a * dt)
        out.append(v)
        t += dt
    return out


def standard() -> list[Segment]:
    return [
        Segment(5.0, 0.0, 0.0),
        Segment(4.0, -0.8, 1.0),   # gentle braking, about -4 m/s
        Segment(5.0, 0.0, 1.0),
        Segment(6.0, 0.6, 1.0),    # gentle acceleration, about +4 m/s
        Segment(6.0, 0.0, 1.0),
        Segment(2.0, -4.0, 0.5),   # hard braking at the lead's limit, about -10 m/s
        Segment(5.0, 0.0, 0.5),
        Segment(11.0, 0.8, 1.0),   # back to speed
        Segment(18.0, 0.0, 1.0),
    ]


def stopgo() -> list[Segment]:
    return [
        Segment(5.0, 0.0, 0.0),
        Segment(8.0, -2.0, 1.0),   # to a stop (22 m/s / 2 m/s^2 = 11 s with the ramps)
        Segment(4.0, -2.0, 0.0),
        Segment(5.0, 0.0, 1.0),    # standing
        Segment(10.0, 0.8, 1.5),   # away
        Segment(4.0, 0.0, 1.0),
        Segment(4.0, -3.0, 0.5),   # second stop, harder
        Segment(4.0, 0.0, 0.5),
        Segment(12.0, 0.9, 1.5),
        Segment(8.0, 0.0, 1.0),
    ]


def random_cycle(seed: int, duration_s: float = 70.0, v0: float = 22.0, tau: float = 0.5,
                 v_max: float = 25.0, v_min: float = 6.0,
                 hard_brake: float = -4.0) -> list[Segment]:
    """Random cruise / gentle change / hard braking sequence, kept within [v_min, v_max]."""
    rng = random.Random(seed)
    segs = [Segment(3.0, 0.0, 0.0)]
    t, v = 3.0, v0
    while t < duration_s:
        kind = rng.choices(["cruise", "gentle", "hard"], weights=[3, 5, 1])[0]
        ramp = rng.uniform(0.4, 1.5)
        if kind == "cruise":
            segs.append(Segment(rng.uniform(1.0, 5.0), 0.0, ramp))
            dv = 0.0
        elif kind == "gentle":
            u = rng.uniform(-1.5, 1.0)
            hold = rng.uniform(1.0, 6.0)
            dv = u * (hold + ramp)
            if v + dv > v_max or v + dv < v_min:
                u, hold = -u, hold
                dv = u * (hold + ramp)
                if v + dv > v_max or v + dv < v_min:
                    u, hold, dv = 0.0, 2.0, 0.0
            segs.append(Segment(hold, u, ramp))
        else:
            u = rng.uniform(hard_brake, hard_brake * 0.6)
            ramp = rng.uniform(0.3, 0.8)
            max_dv = v - v_min
            hold = max(0.3, min(rng.uniform(0.5, 3.0), max_dv / -u - ramp))
            dv = u * (hold + ramp)
            segs.append(Segment(hold, u, ramp))
        t += segs[-1].hold_s + segs[-1].ramp_s
        v = min(v_max, max(v_min, v + dv))
    segs.append(Segment(3.0, 0.0, 1.0))
    return segs


SCENARIOS = {"standard": standard, "stopgo": stopgo}


def make(name: str, seed: int = 0) -> list[tuple[float, float]]:
    if name == "random":
        return breakpoints(random_cycle(seed))
    return breakpoints(SCENARIOS[name]())


def to_csv(pts: list[tuple[float, float]]) -> str:
    lines = ["t_s,u_mps2"] + [f"{t:.3f},{u:.4f}" for t, u in pts]
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("name", choices=[*SCENARIOS, "random"])
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--info", action="store_true", help="print duration and speed range")
    args = ap.parse_args(argv)
    pts = make(args.name, args.seed)
    if args.info:
        v = lead_speed(pts, 22.0, 0.5)
        print(f"duration {pts[-1][0]:.1f} s, lead speed {min(v):.1f}..{max(v):.1f} m/s, "
              f"end {v[-1]:.1f}")
        return 0
    sys.stdout.write(to_csv(pts))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
