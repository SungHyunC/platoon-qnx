# Platoon: specification and targets

Written on 2026-12-08, before the measured experiments on the QNX guest. What had
been run before this document: development runs of the reference simulation
(`sim/refsim.c`, the same core code in simulated time) used to tune the parameters,
two smoke runs on the guest to bring the programs up, and the offline evaluation of
the learned predictor (§6.1). None of these is reported as a result of the
experiments below. Targets that are not met are reported as not met
(docs/RESULTS.md).

This is a simulation. Every parameter (config/platoon.yaml) is an assumption chosen
for a plausible heavy truck, not a measured property of a real truck, radar or radio.
Nothing here is meant for, or validated for, a real vehicle.

## 1. What is simulated

Four trucks in one lane: a lead that follows a scripted drive cycle and three
followers. Everything runs in one QNX 8.0 guest (QEMU x86_64, 4 virtual CPUs):

| Process | What it is | Priority |
|---|---|---|
| `world` | longitudinal dynamics of every truck at 1 kHz; each truck's radar (gap, range rate) and actuator as devices `/dev/platoon/<i>/sensor`, `/dev/platoon/<i>/accel` | FIFO 62 |
| `truck` (one per truck) | supervisor 100 Hz, controller 100 Hz, beacon rx/tx 20 Hz, log writer | FIFO 60 / 55 / 50 / 8 |
| `v2vlink` | the radio between the trucks: delay, jitter, loss, loss bursts, blackout | FIFO 50 |
| `predictor` | learned estimate of the predecessor's desired acceleration | SPORADIC 12 (6 when its budget is used up) |

The guest's network stack (`io-sock`) runs at priority 21 in this image.

Vehicle: position, speed and acceleration; the acceleration follows the command with
a first-order lag `tau` (0.5 s) within `[a_min, a_max]`. Braking capability `b_i =
-a_min,i`: 4.0 (lead), 4.5, 4.5, 5.0 m/s² (each follower brakes at least as hard as
the truck in front of it).

Controller: constant time-gap CACC after Ploeg et al. (2011),
`h u̇ = -u + kp e + kd ė + u_ff` with spacing error `e = gap - (d0 + h v)`, where
`u_ff` is an estimate of the predecessor's desired acceleration from its beacons
(§6). Without fresh beacons the same law runs without `u_ff` on a longer time gap
(ACC). Gains `kp = 0.2`, `kd = 0.7` (Ploeg's starting values), `d0 = 5 m`.

Supervisor (core/supervisor.h): the only writer of the actuator. It uses the truck's
own radar only, never V2V and never the predictor. Gap invariant:

    d_safe = d_min + v_f t_r + a_f t_r²/2 + (v_f + a_f t_r)²/(2 b_f) - v_p²/(2 b_p)

(at least `d_min`), the longitudinal safe distance of RSS (Shalev-Shwartz et al.,
2017) with the follower's present acceleration carried through the response time.
`t_r = 0.61 s` = radar period 0.05 + supervisor period 0.01 + actuator lag 0.5 +
margin 0.05; `d_min = 2.0 m`. It brakes with `b_f` when `gap < d_safe + 0.3 m` and
holds the brake until `gap > d_safe + 1.0 m`; it forbids acceleration below
`d_safe + 3.0 m`. It also decides the mode: CACC while beacons are fresh (newest
younger than 0.5 s, and fresh for 1.0 s before CACC is entered again), ACC otherwise,
FALLBACK (its own simple law on a 1.6 s gap) when the controller's proposal is
older than 50 ms, EMERGENCY braking (3 m/s²) when the radar sample is older than
0.2 s.

World: when a truck's actuator connection closes (the process died) or stays silent
for 0.1 s, the world brakes that truck with 2 m/s² (dead-man).

## 2. Drive cycle

`standard` (host/platoon/scenario.py), lead desired acceleration, 69 s after 5 s of
steady following at 22 m/s:

| Scenario time | Lead |
|---|---|
| 5-11 s | gentle braking, -0.8 m/s² |
| 16-24 s | gentle acceleration, +0.6 m/s² |
| **30.0-33.0 s** | **hard braking at its limit, -4 m/s² (22 → 12 m/s)** |
| 38-51 s | back to speed, +0.8 m/s² |

`run.seed` sets the radar noise and the link's random draws; seeds 1, 2, 3 are used.

## 3. Measures

All computed by host/platoon/metrics.py from the logs of a run, over scenario time
0-69 s. The "true" values come from the world's own states (world.csv, 100 Hz), not
from what the trucks measured.

| Name | Meaning |
|---|---|
| `collisions` | number of followers whose gap reached 0 |
| `min_gap_m` | smallest bumper-to-bumper gap of any follower |
| `true margin` | gap - d_safe, with d_safe computed from the true speeds and acceleration |
| `min_true_margin_m` | its minimum over the run and the followers |
| `true_violation_s` | total time with true margin < 0, summed over the followers |
| `violation_episodes` | number of separate stretches with true margin < 0 |
| `max_unbraked_ms` | over all such stretches: the longest time from its start until the supervisor's brake was in effect (0 if it already was) |
| `sup_brake_events`, `sup_brake_s` | how often and how long the supervisor's brake override was on |
| `cacc_share` | share of follower time in CACC mode |
| `fallback_s`, `emergency_s`, `deadman_s` | time in those modes, summed over the followers |
| `l2_gain_max` | string stability: largest ratio of the L2 norms of the accelerations of truck i and truck i-1 over the cycle (Ploeg 2011); below 1: disturbances shrink along the platoon |
| `beacon_age_p95_ms` | 95th percentile of the age of the newest beacon at the controller |
| `pred_timeouts` | requests to the learned predictor not answered within 2 ms |

Run health, from the world's `done` file and the logs: `late_wakeups` and
`max_late_ms` (physics wake-ups that came 1 ms or more after their tick; the missed
steps are computed at once), `log_dropped` (log rows lost because a ring was full).

## 4. Safety targets

The proposal's target was: in every run with the supervisor on, no collision and no
time below the safe distance. The second half cannot hold in its literal form for
this design, and we say so before measuring: the supervisor sees the gap through a
radar that samples every 50 ms and acts every 10 ms, so the true gap can fall below
d_safe up to about 60 ms before it is noticed. That detection time is part of `t_r`:
d_safe is the distance at which the truck must have started braking, counting the
time to notice. The testable targets, for every run with the supervisor on and
running:

- **S1** `collisions = 0`.
- **S2** `min_gap_m >= d_min = 2.0 m`.
- **S3** `max_unbraked_ms <= 60`: every stretch with the true gap below d_safe is met
  by the brake override within one radar period plus one supervisor period.

`true_violation_s` is reported for every run as it is, together with these.

Exceptions, stated now: in P4 at load priority 61 the supervisor itself is starved
(beyond the design; observed, no target). In P5, the killed truck has no supervisor
until it is restarted; for it S1 and S2 apply, and its protection in that time is the
world's dead-man braking.

## 5. Experiments

Common: 4 trucks, `standard` cycle, CACC with h = 0.8 s, supervisor on, learned
predictor with the constant-rate estimate as fallback (§6), link delay 20 ms, jitter
5 ms, no loss. Each run is about 80 s on the guest. Each row's runs: seeds 1-3
unless noted.

### P1 Baseline

| Run | Setting | Seeds |
|---|---|---|
| `p1_cacc08` | CACC, h = 0.8 s | 1-3 |
| `p1_acc16` | ACC (radar only), h = 1.6 s, started at 1.6 s gaps | 1-3 |
| `p1_acc08` | ACC with the CACC gap, h = 0.8 s | 1-3 |
| `p1_acc08_nosup` | same, supervisor off | 1 |
| `p1_cacc08_nosup` | CACC, supervisor off | 1 |

Expected: CACC at 0.8 s is string stable (`l2_gain_max < 1`) and needs no
intervention; ACC at the same gap is not safe on its own (the development runs had a
collision without the supervisor), and with the supervisor it holds S1-S3 by braking.

### P2 Link degradation

| Run | Setting | Seeds |
|---|---|---|
| `p2_d<D>_l<L>` | delay D ∈ {20, 100, 200, 400} ms × independent loss L ∈ {0, 10, 20, 30} % | 1 |
| `p2_d<D>_l<L>_ff<F>` | estimator F ∈ {none, zoh, ca, kalman} instead of the learned one, for (D, L) ∈ {(100, 0), (400, 0), (100, 30), (400, 30)} | 1 |
| `p2_d<D>_l<L>_nosup` | supervisor off, (D, L) ∈ {(20, 0), (400, 30)} | 1 |

Reported per cell: min gap, true violation time, supervisor interventions, CACC
share, string gain. Expected: with old or missing beacons the trucks spend more time
in ACC (longer gap); S1-S3 hold in every cell.

### P3 Blackout during the hard braking

| Run | Setting | Seeds |
|---|---|---|
| `p3_black` | no beacon at all from 29.5 to 32.5 s | 1-3 |
| `p3_black_nosup` | same, supervisor off | 1 |

Reported: per follower, time from the blackout to ACC, time from the end of the
blackout back to CACC, min gap. Expected by design: ACC within 0.52 s of the blackout
start (the newest beacon turns 0.5 s old, plus one supervisor period); CACC again
about 1.0 s after beacons return; S1-S3 hold.

### P4 CPU load

`cpuhog -n 4 -p P -d 20` (four spinning SCHED_FIFO threads, one per virtual CPU) from
scenario time 25 s to 45 s, which covers the hard braking.

| Run | P | Below the load | Expected | Seeds |
|---|---|---|---|---|
| `p4_hog15` | 15 | predictor, log writers | predictor answers time out; controllers use the fallback estimate; no change in safety | 1-2 |
| `p4_hog40` | 40 | ... and io-sock | if loopback delivery needs io-sock's own threads: beacons stop, ACC; otherwise as at 15 | 1-2 |
| `p4_hog58` | 58 | ... and beacon threads, v2vlink, controllers | FALLBACK in every follower within 50 ms; no V2V | 1-2 |
| `p4_hog61` | 61 | ... and the supervisors | only the world runs: watchdog dead-man braking (beyond the design, no target) | 1 |

S1-S3 apply to P = 15, 40, 58.

### P5 Process kill

SIGKILL at scenario time 30.0 s (the start of the hard braking), sent by
`platoonctl kill`, which logs the scenario time it was sent at; slm restarts the
process.

| Run | Killed | Reported | Seeds |
|---|---|---|---|
| `p5_kill_truck2` | the middle follower | time from the kill to dead-man braking (event `deadman_gone`) and to the restarted truck's first command (`ctrl_resume`); min gap | 1-3 |
| `p5_kill_pred` | the learned predictor | time on the fallback estimate | 1-3 |
| `p5_kill_v2v` | the link emulator | time without beacons, time to ACC and back to CACC | 1-3 |

Expected: dead-man braking a few milliseconds after the kill, well before the 0.1 s
watchdog (the world learns of it from the closed connection); no safety-relevant
change when the predictor dies; ACC within 0.52 s when the link dies.

## 6. The learned predictor

### 6.1 Offline (measured during development, before this document)

Network 18 → 32 → 32 → 1 (ReLU) in pure C (core/mlp.c), trained with numpy on
reference-simulation data (host/platoon/train.py): random drive cycles and link
conditions, test set on held-out drive cycles. It predicts a correction to the
constant-rate (CA) extrapolation. Compared with: last value held (ZOH), constant
rate (CA), Kalman filter. Measure: RMSE of the estimate of the predecessor's desired
acceleration now, by age of the newest beacon. These numbers already exist
(experiments/summary/predictor_offline.json) and are reported with this note.

### 6.2 In the loop

Goal: show that the learned predictor cannot make the platoon less safe, and report
honestly whether it helps. It is isolated: its own process, SCHED_SPORADIC with a
budget of 2 ms per 10 ms, a channel without priority inheritance, an answer awaited
for at most 2 ms (`TimerTimeout`) and checked against [-6, 2] m/s², and it never
reaches the supervisor. P2 compares it with the three baselines and with no
feed-forward; P4 (load 15) and P5 (kill) take it away. The development runs showed no
closed-loop advantage over CA or Kalman; if that holds on the guest, it is reported as
such.

## 7. Validity of a run

- A run where not every truck connected (`all_connected` missing) is invalid; it is
  repeated and the repetition is noted.
- `log_dropped > 0`: the logs are incomplete; flagged.
- The guest runs under KVM inside WSL2 on Windows, and its virtual CPUs can be held
  up by the host. The smoke runs showed physics wake-ups up to 14 ms late, in
  clusters. Every run reports `late_wakeups` and `max_late_ms`, and the world logs
  each wake-up 2 ms or more late as an event (`world_late`). A run with
  `max_late_ms > 20` is flagged, not discarded.
- Timing numbers (restart times, wake-up delays) describe this guest on this host and
  are only compared with each other; they are not measurements of QNX.

## References

- J. Ploeg, B. T. M. Scheepers, E. van Nunen, N. van de Wouw, H. Nijmeijer, "Design
  and experimental evaluation of cooperative adaptive cruise control", 14th IEEE ITSC,
  2011.
- S. Shalev-Shwartz, S. Shammah, A. Shashua, "On a formal model of safe and scalable
  self-driving cars", arXiv:1708.06374, 2017.
