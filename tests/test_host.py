"""Host-side checks: the Python mirrors of C code agree with the C code.

Needs tests/build/libplatoon.so (make -C tests lib).
"""

from __future__ import annotations

import ctypes
import sys
from pathlib import Path

import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))

from platoon import config, metrics, scenario

LIB = ROOT / "tests" / "build" / "libplatoon.so"


@pytest.fixture(scope="module")
def lib() -> ctypes.CDLL:
    if not LIB.exists():
        pytest.skip("build the library first: make -C tests lib")
    lib = ctypes.CDLL(str(LIB))
    lib.pl_safe_distance.restype = ctypes.c_double
    lib.pl_safe_distance.argtypes = [ctypes.c_double] * 7
    return lib


def test_safe_distance_matches_c(lib: ctypes.CDLL) -> None:
    rng = np.random.default_rng(1)
    for _ in range(2000):
        v_f = float(rng.uniform(0, 35))
        a_f = float(rng.uniform(-5, 1.5))
        v_p = float(rng.uniform(0, 35))
        t_r, b_s, b_p, d_min = 0.61, float(rng.uniform(3, 6)), float(rng.uniform(3, 6)), 2.0
        c = lib.pl_safe_distance(t_r, b_s, b_p, d_min, v_f, a_f, v_p)
        py = float(metrics.safe_distance(np.array([v_f]), np.array([a_f]), np.array([v_p]), t_r,
                                         b_s, b_p, d_min)[0])
        assert py == pytest.approx(c, abs=1e-9)


def test_conf_text_has_every_key() -> None:
    cfg = config.load()
    text = config.to_conf_text(cfg)
    keys = {line.split("=", 1)[0] for line in text.splitlines() if "=" in line}
    for key in ("sup.t_r_s", "sup.trigger_m", "truck.a_min", "v2v.delay_s", "ff.kind"):
        assert key in keys


def test_overrides_reject_unknown_keys() -> None:
    cfg = config.load()
    with pytest.raises(KeyError):
        config.apply_overrides(cfg, {"sup.no_such_key": 1})
    out = config.apply_overrides(cfg, {"v2v.delay_s": 0.2})
    assert out["v2v"]["delay_s"] == 0.2


def test_standard_scenario_hard_brake() -> None:
    pts = scenario.make("standard", 0)
    t = np.array([p[0] for p in pts])
    u = np.array([p[1] for p in pts])
    assert np.all(np.diff(t) > 0)
    # the hard brake: -4 m/s^2 held between 30.5 and 32.5 s
    hard = (t >= 30.5) & (t <= 32.5)
    assert hard.any() and np.all(u[hard] == pytest.approx(-4.0))


def test_replay_frame_times_slow_motion() -> None:
    from platoon import replay

    times = replay.frame_times(10.0, 11.0, 10, slow=(10.25, 10.55, 0.1))
    t = [x for x, _ in times]
    assert t[0] == 10.0 and np.all(np.diff(t) > 0) and t[-1] < 11.0
    # inside the window a frame moves 0.01 s of scenario time instead of 0.1 s
    slow = [x for x, s in times if s < 1.0]
    assert 24 <= len(slow) <= 27
    assert np.diff(slow) == pytest.approx(0.01)
    assert all(10.25 <= x < 10.55 for x in slow)


def test_replay_term_lines(tmp_path: Path) -> None:
    from platoon import replay

    (tmp_path / "run.yaml").write_text(
        "faults:\n- bin/platoonctl kill 30 1\n- bin/platoonctl watch 26 40\n")
    (tmp_path / "fault1.log").write_text("signal 9 to pid 7 at scenario time 30.0002 s\n")
    (tmp_path / "fault2.log").write_text(
        "t   26.001 s  truck 2  src truck    pid 7\n"
        "t   30.001 s  truck 2  src truck -> deadman  pid 7 -> 0\n"
        "no time on this line\n")
    cmds, lines = replay.read_term(tmp_path)
    assert cmds == ["bin/platoonctl kill 30 1", "bin/platoonctl watch 26 40"]
    assert [t for t, _ in lines] == [26.001, 30.0002, 30.001]
    assert lines[1][1].startswith("signal 9")
