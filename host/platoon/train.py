"""Train the learned predictor and compare it with the three baselines.

The predictor estimates the predecessor's desired acceleration *now* (the feedforward
term u_{i-1} of the CACC law) from the beacons received so far: the newest one may be
tens to hundreds of milliseconds old, and some may be lost. Baselines (core/ff.c):
zero-order hold of the newest value (zoh), constant-rate extrapolation (ca), and a
Kalman filter on [u, du/dt] (kalman).

Data: the host reference simulation (tests/build/refsim -D) on random drive cycles and
random link conditions, one record per follower and controller tick:
    features (core/ff.c ff_mlp_features), target u_{i-1}(now), newest u, its age,
    and the three baseline estimates.
Scenario seeds are split into training and test sets; nothing of a test drive cycle
is seen in training.

The network: 18 -> 32 -> 32 -> 1, ReLU, trained in numpy (Adam, MSE) to predict
(u_{i-1}(now) - u_ca) / 3, a correction to the constant-rate estimate (core/ff.c).
Exported to core/mlp_weights.h for the C inference.

    python -m platoon.train data   [--n-train 48 --n-test 16 --jobs 4]
    python -m platoon.train fit    [--epochs 40]
    python -m platoon.train report             (offline errors, test set)

All of this is a simulation study: the drive cycles are generated, not recorded.
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import zlib
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from typing import Any

import numpy as np

from . import config, refsim

ROOT = config.ROOT
# PLATOON_DATA_DIR moves the generated data (about 0.5 GB) off a slow file system
DATA = Path(os.environ.get("PLATOON_DATA_DIR", ROOT / "experiments" / "data" / "predictor"))
WEIGHTS_H = ROOT / "core" / "mlp_weights.h"
SUMMARY = ROOT / "experiments" / "summary" / "predictor_offline.json"

NF = 18
NREC = NF + 6
U_SCALE = 3.0
AGE_BINS = [0.0, 0.05, 0.1, 0.2, 0.3, 0.5, 1.0]

# link conditions drawn for the data runs: (delay s, jitter s, loss, GE p_gb, GE p_bg)
LINKS = [
    (0.02, 0.005, 0.0, 0.0, 1.0),
    (0.1, 0.01, 0.1, 0.0, 1.0),
    (0.2, 0.02, 0.2, 0.0, 1.0),
    (0.4, 0.03, 0.3, 0.0, 1.0),
    (0.1, 0.01, 0.0, 0.05, 0.25),   # bursts: mean length 4 beacons
    (0.2, 0.02, 0.0, 0.1, 0.2),
]


def _one_run(args: tuple[str, int, int, str]) -> str:
    split, seed, link_idx, out = args
    d, j, loss, pgb, pbg = LINKS[link_idx]
    run_dir = DATA / "runs" / f"{split}_{seed:03d}"
    ov = {"v2v.delay_s": d, "v2v.jitter_s": j, "v2v.loss": loss, "v2v.ge_p_gb": pgb,
          "v2v.ge_p_bg": pbg, "v2v.ge_loss_bad": 1.0, "run.seed": 1000 + seed,
          "ff.kind": "zoh"}
    refsim.write_inputs(run_dir, ov, "random", seed)
    dump = DATA / f"{split}_{seed:03d}.f32"
    dump.unlink(missing_ok=True)
    subprocess.run([str(refsim.REFSIM), "-q", "-c", str(run_dir / "platoon.conf"), "-o",
                    str(run_dir), "-D", str(dump)], check=True)
    return out


def make_data(n_train: int, n_test: int, jobs: int) -> None:
    DATA.mkdir(parents=True, exist_ok=True)
    tasks = []
    rng = np.random.default_rng(7)
    for k in range(n_train):
        tasks.append(("train", 100 + k, int(rng.integers(len(LINKS))), "train"))
    for k in range(n_test):
        tasks.append(("test", 500 + k, k % len(LINKS), "test"))
    with ProcessPoolExecutor(max_workers=jobs) as ex:
        list(ex.map(_one_run, tasks))
    meta = {"n_train": n_train, "n_test": n_test, "links": LINKS,
            "tasks": [{"split": s, "seed": sd, "link": li} for s, sd, li, _ in tasks]}
    (DATA / "meta.json").write_text(json.dumps(meta, indent=1))
    print(f"data: {len(tasks)} runs in {DATA}")


def load(split: str) -> np.ndarray:
    files = sorted(DATA.glob(f"{split}_*.f32"))
    if not files:
        raise SystemExit(f"no {split} data in {DATA}: run 'python -m platoon.train data'")
    arr = np.concatenate([np.fromfile(f, dtype=np.float32).reshape(-1, NREC) for f in files])
    return arr[np.all(np.isfinite(arr), axis=1)]


# ---- the network --------------------------------------------------------------------

def init_params(rng: np.random.Generator, h1: int = 32, h2: int = 32) -> dict[str, np.ndarray]:
    def he(n_in: int, n_out: int) -> np.ndarray:
        return rng.normal(0.0, np.sqrt(2.0 / n_in), size=(n_out, n_in)).astype(np.float64)

    return {"w1": he(NF, h1), "b1": np.zeros(h1), "w2": he(h1, h2), "b2": np.zeros(h2),
            "w3": he(h2, 1)[0] * 0.1, "b3": np.zeros(1)}


def forward(p: dict[str, np.ndarray], x: np.ndarray) -> tuple[np.ndarray, tuple[Any, ...]]:
    z1 = x @ p["w1"].T + p["b1"]
    a1 = np.maximum(z1, 0.0)
    z2 = a1 @ p["w2"].T + p["b2"]
    a2 = np.maximum(z2, 0.0)
    y = a2 @ p["w3"] + p["b3"][0]
    return y, (x, z1, a1, z2, a2)


def backward(p: dict[str, np.ndarray], cache: tuple[Any, ...],
             dy: np.ndarray) -> dict[str, np.ndarray]:
    x, z1, a1, z2, a2 = cache
    g: dict[str, np.ndarray] = {}
    g["w3"] = a2.T @ dy
    g["b3"] = np.array([dy.sum()])
    da2 = np.outer(dy, p["w3"])
    dz2 = da2 * (z2 > 0)
    g["w2"] = dz2.T @ a1
    g["b2"] = dz2.sum(axis=0)
    da1 = dz2 @ p["w2"]
    dz1 = da1 * (z1 > 0)
    g["w1"] = dz1.T @ x
    g["b1"] = dz1.sum(axis=0)
    return g


def fit(epochs: int, seed: int = 0, batch: int = 512, lr: float = 2e-3) -> None:
    tr = load("train")
    x = tr[:, :NF].astype(np.float64)
    y = ((tr[:, NF] - tr[:, NF + 4]) / U_SCALE).astype(np.float64)   # residual over ca
    mean = x.mean(axis=0)
    std = x.std(axis=0)
    std[std < 1e-6] = 1.0
    xn = (x - mean) / std
    rng = np.random.default_rng(seed)
    # 10 % of the training runs' records for early stopping (by index block, not shuffled)
    n_val = len(xn) // 10
    xv, yv = xn[-n_val:], y[-n_val:]
    xt, yt = xn[:-n_val], y[:-n_val]
    p = init_params(rng)
    m = {k: np.zeros_like(v) for k, v in p.items()}
    v = {k: np.zeros_like(val) for k, val in p.items()}
    b1, b2, eps, t = 0.9, 0.999, 1e-8, 0
    best, best_p = np.inf, None
    for ep in range(epochs):
        order = rng.permutation(len(xt))
        for s in range(0, len(order), batch):
            idx = order[s:s + batch]
            out, cache = forward(p, xt[idx])
            dy = 2.0 * (out - yt[idx]) / len(idx)
            g = backward(p, cache, dy)
            t += 1
            for k in p:
                m[k] = b1 * m[k] + (1 - b1) * g[k]
                v[k] = b2 * v[k] + (1 - b2) * g[k] * g[k]
                mh = m[k] / (1 - b1 ** t)
                vh = v[k] / (1 - b2 ** t)
                p[k] -= lr * mh / (np.sqrt(vh) + eps)
        val = float(np.mean((forward(p, xv)[0] - yv) ** 2))
        if val < best:
            best, best_p = val, {k: val_.copy() for k, val_ in p.items()}
        if ep % 5 == 0 or ep == epochs - 1:
            print(f"epoch {ep:3d}  val rmse {np.sqrt(val) * U_SCALE:.4f} m/s^2")
        if ep == int(epochs * 0.7):
            lr *= 0.3
    assert best_p is not None
    export(best_p, mean, std, len(xt))
    print(f"exported {WEIGHTS_H} (best val rmse {np.sqrt(best) * U_SCALE:.4f} m/s^2)")


def _c_array(a: np.ndarray) -> str:
    if a.ndim == 1:
        return "{ " + ", ".join(f"{float(x):.8g}f" for x in a) + " }"
    return "{\n" + ",\n".join("    " + _c_array(r) for r in a) + "\n}"


def export(p: dict[str, np.ndarray], mean: np.ndarray, std: np.ndarray, n_train: int) -> None:
    blob = b"".join(np.asarray(a, dtype=np.float32).tobytes()
                    for a in (mean, std, p["w1"], p["b1"], p["w2"], p["b2"], p["w3"], p["b3"]))
    model_id = zlib.crc32(blob) & 0xFFFFFFFF
    h1, h2 = p["w1"].shape[0], p["w2"].shape[0]
    text = f"""/*
 * mlp_weights.h - GENERATED by host/platoon/train.py (do not edit).
 * Learned predictor: {NF} -> {h1} -> {h2} -> 1, ReLU, trained on {n_train} records of
 * the host reference simulation (random drive cycles and link conditions).
 * Output: (u_pred(now) - constant-rate estimate) / {U_SCALE:g} (core/ff.c FF_MLP).
 */
#ifndef PL_MLP_WEIGHTS_H
#define PL_MLP_WEIGHTS_H

#define MLP_TRAINED  1
#define MLP_MODEL_ID 0x{model_id:08x}u
#define MLP_NF {NF}
#define MLP_H1 {h1}
#define MLP_H2 {h2}

static const float mlp_x_mean[MLP_NF] = {_c_array(mean)};
static const float mlp_x_std[MLP_NF] = {_c_array(std)};
static const float mlp_w1[MLP_H1][MLP_NF] = {_c_array(p["w1"])};
static const float mlp_b1[MLP_H1] = {_c_array(p["b1"])};
static const float mlp_w2[MLP_H2][MLP_H1] = {_c_array(p["w2"])};
static const float mlp_b2[MLP_H2] = {_c_array(p["b2"])};
static const float mlp_w3[MLP_H2] = {_c_array(p["w3"])};
static const float mlp_b3 = {float(p["b3"][0]):.8g}f;

#endif /* PL_MLP_WEIGHTS_H */
"""
    WEIGHTS_H.write_text(text)


def read_weights() -> tuple[dict[str, np.ndarray], np.ndarray, np.ndarray]:
    """Parse core/mlp_weights.h back (the report uses exactly what C uses)."""
    import re

    text = WEIGHTS_H.read_text()

    def arr(name: str) -> np.ndarray:
        m = re.search(rf"{name}\[[^=]*=\s*(\{{.*?\}});", text, re.S)
        if m is None:
            raise ValueError(name)
        nums = re.findall(r"-?\d+\.?\d*(?:e[-+]?\d+)?", m.group(1).replace("f", ""))
        return np.array([float(n) for n in nums])

    h1 = int(re.search(r"#define MLP_H1 (\d+)", text).group(1))  # type: ignore[union-attr]
    h2 = int(re.search(r"#define MLP_H2 (\d+)", text).group(1))  # type: ignore[union-attr]
    b3 = float(re.search(r"mlp_b3 = (-?[\d.e+-]+)f", text).group(1))  # type: ignore[union-attr]
    p = {"w1": arr("mlp_w1").reshape(h1, NF), "b1": arr("mlp_b1"),
         "w2": arr("mlp_w2").reshape(h2, h1), "b2": arr("mlp_b2"), "w3": arr("mlp_w3"),
         "b3": np.array([b3])}
    return p, arr("mlp_x_mean"), arr("mlp_x_std")


def report() -> dict[str, Any]:
    te = load("test")
    p, mean, std = read_weights()
    x = (te[:, :NF].astype(np.float64) - mean) / std
    target = te[:, NF].astype(np.float64)
    u0 = te[:, NF + 1].astype(np.float64)   # newest received value
    age = te[:, NF + 2].astype(np.float64)
    est = {
        "zoh": te[:, NF + 3].astype(np.float64),
        "ca": te[:, NF + 4].astype(np.float64),
        "kalman": te[:, NF + 5].astype(np.float64),
        "mlp": np.clip(te[:, NF + 4] + U_SCALE * forward(p, x)[0], -6.0, 2.0),
    }
    out: dict[str, Any] = {"records": int(len(te)), "bins_s": AGE_BINS, "rmse": {}, "count": []}
    for name, e in est.items():
        out["rmse"][name] = {"all": float(np.sqrt(np.mean((e - target) ** 2)))}
    # by the age of the newest beacon (the prediction horizon)
    for lo, hi in zip(AGE_BINS[:-1], AGE_BINS[1:], strict=True):
        m = (age >= lo) & (age < hi)
        out["count"].append(int(m.sum()))
        for name, e in est.items():
            out["rmse"][name][f"{lo:.2f}-{hi:.2f}"] = (
                float(np.sqrt(np.mean((e[m] - target[m]) ** 2))) if m.any() else None)
    # where the predecessor's command changes (ramps, braking onsets): |du/dt| proxy
    changing = np.abs(target - u0) > 0.2
    out["changing_share"] = float(changing.mean())
    for name, e in est.items():
        err = e[changing] - target[changing]
        out["rmse"][name]["changing"] = float(np.sqrt(np.mean(err ** 2)))
    SUMMARY.parent.mkdir(parents=True, exist_ok=True)
    SUMMARY.write_text(json.dumps(out, indent=1))
    keys = list(out["rmse"]["zoh"].keys())
    print(f"test records {out['records']}; RMSE of the estimate of u_(i-1)(now), m/s^2")
    print("age bin".ljust(12) + "".join(n.rjust(9) for n in est) + "   n")
    for k_i, k in enumerate(keys):
        n = "" if k in ("all", "changing") else str(out["count"][k_i - 1])
        print(k.ljust(12) + "".join(
            (f"{out['rmse'][nm][k]:9.4f}" if out["rmse"][nm][k] is not None else "        -")
            for nm in est) + f"   {n}")
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("data")
    d.add_argument("--n-train", type=int, default=48)
    d.add_argument("--n-test", type=int, default=16)
    d.add_argument("--jobs", type=int, default=4)
    f = sub.add_parser("fit")
    f.add_argument("--epochs", type=int, default=40)
    f.add_argument("--seed", type=int, default=0)
    sub.add_parser("report")
    args = ap.parse_args(argv)
    if args.cmd == "data":
        make_data(args.n_train, args.n_test, args.jobs)
    elif args.cmd == "fit":
        fit(args.epochs, args.seed)
    else:
        report()
    return 0


if __name__ == "__main__":
    sys.exit(main())
