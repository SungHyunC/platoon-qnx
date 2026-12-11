# Results

What the runs on the QNX 8.0 guest showed, against the targets that
[SPEC.md](SPEC.md) set before them. Met or not, every number is reported as measured.

> **Simulation, not for real vehicles.** Four simulated trucks on one QNX 8.0 guest
> (QEMU/KVM in WSL2 on a Windows PC). Every parameter is an assumption
> (`config/platoon.yaml`). Times describe this guest on this host, are compared only
> with each other, and are not measurements of QNX.

The numbers come from one row per run in `experiments/summary/p<N>_qnx.json`, made
from the run logs by `python -m platoon.experiments summary` and gathered into
`experiments/summary/tables_qnx.md` by `python -m platoon.report tables`. The raw
logs are not committed. All results below are from one commit, 063ada0, with the
programs built from it; how that came about is the first section.

**At a glance.** 65 runs, P1 to P5. Over the 59 with the supervisor on and within the
design (all but the five with it switched off and `p4_hog61`, a load above the
supervisor):

| target (SPEC §4) | measured | met |
|---|---|---|
| S1 no collision | 0 collisions | yes |
| S2 gap at least 2 m | smallest gap 9.3 m | yes |
| S3 every stretch below d_safe braked within 60 ms | longest 57 ms | yes |
| the proposal's "no time below the safe distance" | 12 of the 59 runs had some: at most 0.25 s in a run, at most 0.79 m inside d_safe | no |

- With the supervisor off, radar-only control at the CACC gap collided
  (`p1_acc08_nosup`); the four other runs without it did not.
- The first set of runs found a wait in the truck that was meant to end after 2 ms
  and did not (section 1). We fixed it and ran everything again; the numbers here are
  from the second set.
- In the loop, the learned predictor was no better than the constant-rate estimate or
  the Kalman filter, and worse than both at 400 ms of delay (section 7). S1-S3 held in
  every run with it; its answer never reaches the supervisor.
- 11 of the 65 runs are flagged because the host held up a physics wake-up by more
  than 20 ms, and the trucks' logs show stalls that this flag does not catch
  (section 8). No run was discarded or repeated.

## 1. What P4 found first: a timeout that did not hold

The first full set of runs used a truck in which the controller asked the learned
predictor with a `MsgSend` bounded by a 2 ms `TimerTimeout` (`_NTO_TIMEOUT_SEND |
_NTO_TIMEOUT_REPLY`), on a channel without `_NTO_CHF_UNBLOCK`. The design said: if
the predictor is late, the controller does not wait for it. Experiment P4 (a CPU
load on every virtual CPU from 25 to 45 s) showed otherwise. In every run with the
load above the predictor (priority 15 or 40), one controller's call did not return
for the whole load:

| run (first set) | controller that stopped | silent for | its truck driven by the supervisor's own law (FALLBACK) | collisions |
|---|---|---|---|---|
| `p4_hog15_s1` | truck 1 | 20.00 s | 19.87 s | 0 |
| `p4_hog15_s2` | truck 3 | 20.00 s | 19.95 s | 0 |
| `p4_hog40_s1` | truck 3 | 20.00 s | 19.90 s | 0 |
| `p4_hog40_s2` | truck 2 | 19.99 s | 19.95 s | 0 |
| `p4_hog15_s1`, host loaded | truck 2 | 20.00 s | 18.06 s | 0 |
| `p4_hog15_s2`, host loaded | truck 2 | 20.00 s | 19.95 s | 0 |
| `p4_hog40_s1`, host loaded | truck 3 | 20.03 s | 16.55 s | 0 |

(The last three are the first P4 runs, made while other work loaded the host; see
section 9.) Each time, the stopped truck's count of predictor timeouts did not move
during the load and went up by one just after it: the call that hung was its first
one after the load began, and it returned `ETIMEDOUT` once the load was over. The
controller was back 9 to 109 ms after the end of the load. In the runs at 15, the
other two controllers' calls timed out after 2 ms as designed, about 2,000 times
each. (At 40 the load also stops the beacons, and a controller stops asking once it
drops to radar-only control: 38 to 116 timeouts each.) Nothing unsafe followed,
because the supervisor does not trust the controller either: it saw the controller's
proposal age and drove the truck itself. But the claim "the controller waits at most
2 ms" was false.

`qnx/tools/replytimeout.c` reproduces it with nothing else running on the guest: a
server thread at `SCHED_FIFO` 12 on a `_NTO_CHF_FIXED_PRIORITY` channel, a client at
55 sending every 10 ms with a 2 ms `TimerTimeout`, and four threads at 15 spinning
on the four virtual CPUs from 1 s to 4 s:

```
$ sudo /tmp/replytimeout -n 4 -p
server: channel with _NTO_CHF_FIXED_PRIORITY, SCHED_FIFO 12, answers at once
client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout 2000 us
load:   4 threads at SCHED_FIFO 15 from 1.000 s to 4.000 s
call at 1.001 s took 3000.115 ms: Connection timed out
199 calls: 198 answered, 1 timed out, 0 other errors; longest 3000.115 ms (call at 1.001 s)
probe at 2.501 s:
  thread 1  client  priority 55  REPLY-blocked
  thread 2  server  priority 12  READY
  thread 3  load    priority 15  RUNNING
  thread 4  load    priority 15  READY
  thread 5  load    priority 15  RUNNING
  thread 6  load    priority 15  RUNNING
  thread 7  probe   priority 30  REPLY-blocked
```

Three runs gave one such call each: 3000.115, 3000.103 and 2990.132 ms. The last
lines come from `-p`: a thread at priority 30, above the load, that reads the state
of every thread of the process from procfs (`DCMD_PROC_TIDSTATUS`) halfway through
the load.

Our reading of it: the first request after the load began found the server waiting
in `MsgReceive`. For the kernel the request was received (the client was
REPLY-blocked), but the server got no CPU after that (READY), and the client could not
leave before the server had run; then its call failed with `ETIMEDOUT`. A server that
is slow (`-n 0 -w 5000`), blocked rather than starved (`-s`), or one with a free CPU
(`-n 3`), and the timeout works.
The documentation of
[`TimerTimeout()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timertimeout.html)
names one case in which a `MsgSend` does not unblock on its timeout: the server has
received the message and its channel has `_NTO_CHF_UNBLOCK`. Our channel did not have
it. We have not looked inside the kernel and cannot say why; we have seen it only on
this guest. Part 2 of the [codelab](CODELAB.md) walks through the program and its
outputs.

The fix (commit 98d5f47): the controller no longer sends to the predictor itself. A
`pred` thread of the truck makes the `MsgSend`, without a timeout, and the
controller waits for its answer on a condition variable with a `CLOCK_MONOTONIC`
deadline of 2 ms; while the `pred` thread still waits for an earlier answer, the
controller does not wait at all (`qnx/truck/truck.c`: `pred_call`, `pred_thread`).
Either way it counts a timeout and uses its fallback estimate. `replytimeout -c` does
the same; under the same load every call ended within 3 ms (longest 2.992 ms), and
the probe saw the helper thread, not the client, REPLY-blocked on the starved server.

![P4 at load 15, seed 1, before and after the fix: the age of each controller's latest proposal when its supervisor looked. Before, truck 1's proposal grows to 20 s for the whole load; after, all three stay near 5 ms.](media/p4_timeout_qnx.png)

Because the truck program changed, we ran every experiment again, P1 to P5, with
the fixed programs from one commit. The first set's summaries are kept in
`experiments/summary/set1/`; apart from this section they are not part of the
results.

## 2. P1 Baseline

The `standard` drive cycle: after 5 s of steady following at 22 m/s, the lead brakes
gently, speeds up gently, brakes at its limit (4 m/s², 30-33 s) and gets back to
speed. Worst case over the seeds; "below d_safe" is the range over the seeds.

| run | n | collisions | min gap m | min true margin m | below d_safe s | max unbraked ms | sup brakes | string gain | mean time gap s | late ms |
|---|---|---|---|---|---|---|---|---|---|---|
| `p1_cacc08` CACC, h = 0.8 s | 3 | 0 | 14.8 | 4.81 | 0 | 0 | 0 | 0.95 | 1.07 | 0.0-**31.0** |
| `p1_acc16` radar only, h = 1.6 s | 3 | 0 | 15.2 | -0.25 | 0-0.09 | 23 | 2-3 | 1.10 | 1.90 | 10.5-**45.1** |
| `p1_acc08` radar only, h = 0.8 s | 3 | 0 | 9.3 | -0.51 | 0-0.16 | 29 | 13-14 | 1.12-1.15 | 1.11-1.12 | 0.0-17.5 |
| `p1_acc08_nosup` same, supervisor off | 1 | **1** | **0.0** | -15.48 | 21.51 | 5,640 | 0 | 1.21 | 1.42 | 10.8 |
| `p1_cacc08_nosup` CACC, supervisor off | 1 | 0 | 14.8 | 4.88 | 0 | 0 | 0 | 0.95 | 1.07 | 3.9 |

- **CACC at 0.8 s** needs no help: string stable (gain 0.95, below 1), never below
  d_safe, no supervisor braking, with the supervisor on or off.
- **Radar only at the same 0.8 s is not safe on its own.** With the supervisor off,
  the speed swings grew from truck to truck after the hard braking, and at 39.0 s
  truck 3 ran into truck 2 (truck 2 had come within 2.0 m of truck 1). With the
  supervisor on, it braked 13 to 14 times per run and no truck came closer than 9.3 m.
  The true gap still fell below d_safe for up to 0.16 s per run, and each time the
  brake override was in effect within 29 ms (S3: at most 60 ms).
- **Radar only at twice the gap, 1.6 s**, is not string stable either (gain 1.10).
  The supervisor braked 2 to 3 times per run; the true gap was below d_safe for up to
  0.09 s, braked within 23 ms.
- In `p1_cacc08_s1` truck 1's supervisor sent no command for 150 ms at 39.0 s, after
  the hard braking, and the world's watchdog braked truck 1 for the last 50 ms of it
  (section 8).

![P1, seed 1: the gap of each follower to the truck ahead through the hard braking, for CACC at 0.8 s, radar only at 0.8 s with the supervisor, and radar only at 0.8 s without it, where truck 3 runs into truck 2 at 39 s.](media/p1_gaps_qnx.png)

## 3. P2 Link degradation

CACC at 0.8 s with the learned predictor, while the link delays every beacon by D
(jitter 5 ms) and loses each one independently with probability L. One run per cell.
The same cells with the other estimators are in section 7.

![P2: share of follower time in CACC and string gain for every delay and loss. Up to 200 ms both stay as without faults; at 400 ms with loss the CACC share falls to 0.38, 0.18 and 0.04 and the string gain rises above 1.](media/p2_grid_qnx.png)

Up to 200 ms of delay, at every loss up to 30 %, the faults changed little: the
followers were in CACC at least 98 % of the time, the supervisor never braked, the
true gap stayed at least 4.48 m above d_safe, and the string gain was 0.95-0.96. At
400 ms:

| 400 ms delay | CACC share | sup brakes | min true margin m | below d_safe s | max unbraked ms | string gain | min gap m | late ms |
|---|---|---|---|---|---|---|---|---|
| no loss | 1.00 | 0 | 3.68 | 0 | 0 | 0.97 | 14.2 | **21.7** |
| 10 % loss | 0.38 | 2 | -0.03 | 0.01 | 3 | 1.08 | 17.1 | 0.0 |
| 20 % loss | 0.18 | 2 | 0.56 | 0 | 0 | 1.15 | 17.7 | **23.4** |
| 30 % loss | 0.04 | 2 | 0.36 | 0 | 0 | 1.16 | 17.9 | 8.9 |

- At 400 ms the newest beacon is already 0.40 to 0.45 s old when none is lost (one
  is sent every 50 ms), so a lost beacon or two take it past 0.5 s and the follower
  leaves CACC. It goes back only after 1 s of fresh beacons, which further losses keep
  interrupting. With loss, the followers spent most of the run in ACC, at its 1.6 s
  time gap (hence the larger smallest gap), and switched back and forth. Radar-only
  control is not string stable here either (gain 1.08-1.16; P1's `acc16`: 1.10).
- The supervisor braked twice in each of the three runs with loss, all between 32.6
  and 38.0 s, just after the lead's hard braking. In the 10 % run the true gap was
  below d_safe once, for 0.01 s, and braked within 3 ms.
- The two flagged runs each had a single physics wake-up 2 ms or more late, at 18.1 s
  (no loss) and 17.9 s (20 %), before the hard braking.
- Without the supervisor, at 20 ms (`p2_d020_l00_nosup`) nothing changed (smallest
  true margin 4.88 m), and at 400 ms with 30 % loss (`p2_d400_l30_nosup`) no truck
  came closer than 13.9 m or inside d_safe (margin 0.45 m).

As SPEC expected, old or missing beacons cost time in CACC, and S1-S3 held in every
cell: over the 32 P2 runs with the supervisor on, no collision, smallest gap 9.3 m,
longest unbraked stretch 16 ms.

## 4. P3 Blackout during the hard braking

CACC at 0.8 s, and no beacon gets through from 29.5 to 32.5 s, while the lead brakes
at its limit (30-33 s).

| run | collisions | min gap m | min true margin m | below d_safe s | max unbraked ms | sup brakes | to ACC s (trucks 1, 2, 3) | back to CACC s | late ms |
|---|---|---|---|---|---|---|---|---|---|
| `p3_black_s1` | 0 | 12.0 | 0.11 | 0 | 0 | 6 | 0.50, 0.46, 0.47 | 1.09, 1.04, 1.06 | 8.2 |
| `p3_black_s2` | 0 | 12.1 | -0.79 | 0.25 | 57 | 8 | 0.50, 0.46, 0.47 | 1.09, 1.04, 1.05 | **76.0** |
| `p3_black_s3` | 0 | 12.1 | -0.08 | 0.02 | 0 | 6 | 0.50, 0.46, 0.47 | 1.08, 1.05, 1.05 | 5.8 |
| `p3_black_nosup_s1` supervisor off | 0 | 6.3 | -12.61 | 5.79 | 3,240 | 0 | 0.49, 0.50, 0.46 | 1.07, 1.09, 1.04 | 1.6 |

"To ACC" is counted from the start of the blackout, "back to CACC" from its end.

- Every follower left CACC within 0.50 s, as designed (the newest beacon turns 0.5 s
  old, plus one supervisor period: at most 0.52 s), and was back in CACC 1.04 to
  1.09 s after the radio (beacons fresh for 1.0 s first).
- In ACC at the CACC gap, in the hard braking, the supervisors braked 6 to 8 times per
  run; no truck came closer than 12.0 m. In `s2` the true gap was below d_safe for
  0.25 s in two stretches; the longer took 57 ms to be braked, within S3's 60 ms. That
  stretch began at 31.4 s, before the host held up the guest in this run (from 35 s
  on, up to 76 ms; flagged). Those stalls also made the supervisors take over
  (FALLBACK) for 0.21 s in all and truck 3's go to EMERGENCY for 0.03 s, and at
  66.3 s, after the longest one, the world's watchdog braked all three followers for
  about 0.13 s each.
- With the supervisor off, nobody collided, but truck gaps went down to 6.3 m, 12.6 m
  inside d_safe, and stayed below it for 5.8 s in all.

![P3, seed 1: the mode of each follower and its true gap minus d_safe through the blackout. All three drop to ACC within 0.5 s of the blackout and return to CACC about a second after it; the true margin comes down to 0.11 m and stays above zero.](media/p3_blackout_qnx.png)

## 5. P4 CPU load

Four threads spinning at priority P, one on each virtual CPU, from 25 to 45 s
(`cpuhog -n 4 -p P -d 20`), across the hard braking. S1-S3 apply at 15, 40 and 58;
61 is beyond the design (SPEC §4).

| run | collisions | min gap m | below d_safe s | max unbraked ms | modes in the load | FALLBACK s, 3 trucks | oldest proposal in the load ms | predictor timeouts | late ms |
|---|---|---|---|---|---|---|---|---|---|
| `p4_hog15_s1` | 0 | 14.8 | 0 | 0 | CACC | 0.00 | 5.6 | 6,000 | 1.6 |
| `p4_hog15_s2` | 0 | 14.7 | 0 | 0 | CACC | 0.39 | 42.4 | 6,304 | **80.6** |
| `p4_hog40_s1` | 0 | 12.0 | 0 | 0 | ACC, CACC | 0.00 | 5.7 | 135 | 8.2 |
| `p4_hog40_s2` | 0 | 12.1 | 0.12 | 32 | ACC, CACC | 0.00 | 5.3 | 135 | 0.0 |
| `p4_hog58_s1` | 0 | 19.4 | 0 | 0 | CACC, FALLBACK | 59.85 | 19,995 | 0 | 10.3 |
| `p4_hog58_s2` | 0 | 19.4 | 0 | 0 | CACC, FALLBACK | 59.67 | 19,995 | 0 | **50.7** |
| `p4_hog61_s1` | 0 | 19.4 | 0 | 0 | (no supervisor ran) | 0.03 | - | 0 | 10.8 |

(Late ms in bold: flagged, more than 20 ms; see section 8.)

- **At 15** the load takes the CPU from the predictor (12) and the log writers. Every
  controller call in the load timed out, 2,000 per truck, and each controller went on
  with the constant-rate estimate: CACC throughout, no supervisor braking. On the quiet
  host (`s1`) no controller's latest proposal was older than 5.6 ms. In the first set,
  one truck per run was driven by its supervisor for the whole load (section 1). In
  `s2` the host held up the guest again and again in its first 17 s, before the load
  (the latest physics wake-up 80.6 ms late, at 15.8 s), and once in the load (39.5 ms,
  at 31.8 s): the supervisors took over for 0.39 s in all, the world's watchdog braked
  for 0.21 s, and the oldest proposal in the load was 42.4 ms.
- **At 40** `io-sock` (21) gets no CPU either, so no beacon got through for the whole
  load: each follower dropped to ACC, and the supervisors braked 5 (`s1`) and 6 (`s2`)
  times in all as the gaps closed in the hard braking. The controllers kept running
  (oldest proposal 5.7 ms) and stopped asking the predictor once in ACC (45 timeouts
  each). In `s2` the true gap was below d_safe once, for 0.12 s; the brake override
  came 32 ms into it (S3: at most 60 ms).
- **At 58** the controllers (55) get no CPU: every follower's supervisor drove its
  truck with its own law (FALLBACK) for the whole load, about 20 s each. In both runs
  all three took over 59 ms after the load began, when the newest proposal was 55 ms
  old. SPEC expected "within 50 ms", which leaves out the supervisor's period: it
  takes over at its first look after the proposal has turned 50 ms old, so up to
  60 ms by design (P3's 0.52 s counts the period; this expectation did not). After
  the load, as the followers closed up again in CACC, truck 1's supervisor braked
  once in each run, at 59.2 s, for 20 to 30 ms; the true gap stayed outside d_safe.
- **At 61**, beyond the design, the supervisors (60) get no CPU either and only the
  world (62) runs. No actuator was written for more than 0.1 s, so the world's
  watchdog braked all three followers for the whole load. No collision; the smallest
  gap was 19.4 m.

![P4, seed 1: the mode of each follower from 20 to 50 s for the load at 15, 40, 58 and 61. At 15, CACC throughout; at 40, ACC for the load; at 58, FALLBACK for the load; at 61, the world's dead-man braking for the load.](media/p4_modes_qnx.png)

## 6. P5 Process kill

`SIGKILL` at scenario time 30.0 s, the start of the hard braking (`platoonctl kill`);
slm restarts the process. Three seeds each.

| killed | collisions | min gap m | below d_safe s | dead-man braking after the kill ms | new process drives after ms | on the fallback estimate ms | longest beacon gap ms | late ms |
|---|---|---|---|---|---|---|---|---|
| truck 2 (`p5_kill_truck2`) | 0 | 14.5 | 0 | 0.6-0.9 | 28.8-29.9 | - | - | 0.0-6.2 |
| the learned predictor (`p5_kill_pred`) | 0 | 14.5 | 0 | - | - | 30-40 | - | 0.0-15.9 |
| the link emulator (`p5_kill_v2v`) | 0 | 14.5 | 0 | - | - | - | 28-40 | 0.0-**148.5** |

- **Truck 2.** The world braked truck 2 0.6 to 0.9 ms after the kill: the truck's
  connection to its actuator closed, and the world's `io_close_ocb` set the brake,
  without waiting for the 0.1 s watchdog. slm started a new truck 2 process, whose
  first command came 28.8 to 29.9 ms after the kill. It drove in ACC for its first
  second, until its beacons had been fresh for 1 s (`v2v_recover_s`), and in CACC
  again after that. No supervisor braking was needed in any truck.
- **The learned predictor.** A call to a predictor that has gone fails at once, so no
  call timed out: the controllers used the constant-rate estimate for 30 to 40 ms,
  until slm had restarted the predictor and the trucks had connected to it again.
  CACC throughout.
- **The link emulator.** slm restarted it within 40 ms; the longest gap between
  beacons was 28 to 40 ms, far below the 0.5 s after which a follower leaves CACC, so
  no follower left it, and SPEC's expectation for this case (ACC within 0.52 s) was
  not put to the test; P3 tests it. `s1` is flagged: 2 s after the kill, at 32.07 s,
  a physics wake-up of the world came 148 ms late. The world runs at the guest's highest
  priority, so we put this down to the host. The supervisors took over for 0.01 s in
  all.

![P5, seed 1: acceleration and gap of each follower from 29 to 34 s, with truck 2's process killed at 30.000 s. The world brakes it 0.9 ms later, a new process drives it 29.9 ms after the kill, and the gaps close smoothly through the hard braking.](media/p5_kill_truck2_qnx.png)

## 7. The learned predictor

**Offline**, as SPEC §6.1 says: measured during development, before SPEC.md was
written, on data from the reference simulation, not on the guest
(`python -m platoon.train report`, `experiments/summary/predictor_offline.json`). The
test set is 335,526 controller ticks from 16 drive cycles that the training (48
others) never saw, under six link conditions. RMSE, in m/s², of the estimate of the
predecessor's desired acceleration now, by the age of the newest beacon received:

| newest beacon s | ticks | last value (ZOH) | constant rate (CA) | Kalman | learned |
|---|---|---|---|---|---|
| 0-0.05 | 33,600 | 0.025 | 0.008 | 0.008 | 0.009 |
| 0.05-0.1 | 29,400 | 0.047 | 0.015 | 0.017 | 0.016 |
| 0.1-0.2 | 98,814 | 0.107 | 0.068 | 0.071 | 0.061 |
| 0.2-0.3 | 91,659 | 0.166 | 0.081 | 0.082 | 0.073 |
| 0.3-0.5 | 66,922 | 0.259 | 0.191 | 0.196 | 0.149 |
| 0.5-1.0 | 15,117 | 0.367 | 0.334 | 0.336 | 0.297 |
| all | 335,526 | 0.175 | 0.124 | 0.127 | 0.105 |
| the command had changed by more than 0.2 m/s² since the newest beacon (7.8 % of the ticks) | | 0.599 | 0.417 | 0.424 | 0.346 |

![Offline RMSE of the four estimates by the age of the newest beacon, from 0-50 ms to 500-1000 ms. The learned one is lowest from 100 ms on; under 100 ms it is level with the constant rate and the Kalman filter.](media/predictor_offline.png)

Over all ticks the learned estimate's error is 16 % below the constant rate's. With a
beacon less than 0.1 s old it is no better (0.009 against 0.008 under 0.05 s); from
0.1 s on it is better in every bin, most where the newest beacon is old (0.149 against
0.191 at 0.3-0.5 s) and where the truck ahead has just changed its command (0.346
against 0.417).

**In the loop**, on the guest: P2's estimator cells, the same drive with the learned
estimate replaced by no feed-forward at all (none), the last value held (ZOH), the
constant rate (CA) or the Kalman filter. One run per cell. Each entry: smallest true
margin m / supervisor brakes / string gain.

| delay, loss | learned | none | ZOH | CA | Kalman |
|---|---|---|---|---|---|
| 100 ms, 0 % | 4.94 / 0 / 0.95 | -0.08 / 14 / 1.14 | 3.84 / 0 / 0.97 | 4.98 / 0 / 0.95 | 4.98 / 0 / 0.95 |
| 100 ms, 30 % | 4.81 / 0 / 0.95 | -0.03 / 13 / 1.13 | 3.55 / 0 / 0.98 | 4.83 / 0 / 0.96 | 4.91 / 0 / 0.95 |
| 400 ms, 0 % | 3.68 / 0 / 0.97 | -0.05 / 12 / 1.13 | 0.22 / 1 / 1.04 | 5.05 / 0 / 0.96 | 5.04 / 0 / 0.96 |
| 400 ms, 30 % | 0.36 / 2 / 1.16 | -0.17 / 2 / 1.13 | 0.57 / 0 / 1.16 | 1.55 / 0 / 1.17 | 3.31 / 0 / 1.17 |

- **Without feed-forward**, CACC at 0.8 s is radar-only control at that gap, as in
  P1's `acc08`: 12 to 14 supervisor brakes per run (2 at 400 ms with 30 % loss, where
  the followers were in ACC most of the time anyway), string gain 1.13-1.14, the true
  gap below d_safe for at most 0.04 s per run, braked within 16 ms. Any of the four
  estimates takes most of that away.
- **The last value held** is the worst of the four, most at 400 ms (0.22 m, one
  brake, gain 1.04).
- **The learned estimate** is as good as CA and Kalman at 100 ms, and worse than both
  at 400 ms: 3.68 m against 5.05 and 5.04 m without loss, and with 30 % loss 0.36 m and
  two supervisor brakes against 1.55 m (CA) and 3.31 m (Kalman) and none. The
  reference simulation gives the same at 400 ms without loss (learned 3.81 m, CA
  5.06 m), so that difference is not one run's chance. The training data had a 400 ms
  delay only together with 30 ms of jitter and 30 % loss; P2 has 5 ms of jitter. We
  have not tested whether that is the reason.
- Three of these runs are flagged (section 8): `p2_d400_l00_ffca`, `p2_d100_l30_ffzoh`
  and `p2_d100_l30_ffca`. None of them had a late physics wake-up during the hard
  braking (30-33 s).

**Taken away.** At load 15 (P4) the predictor got no CPU: every controller call in
the load timed out, about 2,000 per truck (the first after its 2 ms wait, the later
ones at once, as the `pred` thread still waited for the first answer), and the
controllers went on with the constant-rate estimate, in CACC throughout. Killed (P5),
its requests failed at once, and the controllers used the constant-rate estimate for
30 to 40 ms until slm had restarted it. Neither changed anything that the
supervisors saw.

**What this shows.** The isolation held: a predictor that is starved, killed or worse
than the baselines did not break S1-S3, because the supervisor does not use it.
Offline it is the most accurate of the four estimates. In the loop it brought nothing
over the constant rate or the Kalman filter, and at 400 ms it was worse. SPEC §6.2
recorded that the development runs had shown no closed-loop advantage over CA or
Kalman; on the guest, that holds.

## 8. Run health

SPEC §7's checks, over the 65 runs:

- Every run was valid: all trucks connected in each, and none was repeated.
- No log row was dropped. In `p5_kill_truck2` the killed process's last 30 to 50 ms
  of rows were still in its ring when it died and are not in its log; the world's
  log covers that time.
- No process died except those P5 killed, and slm restarted each of those.
- Three times the runner waited before a run for the load average to fall below 8
  (it was 13.7, 11.4 and 10.8).

**Late physics wake-ups.** In 43 runs the world's latest physics wake-up was at most
10 ms late, in 54 at most 20 ms. The other 11 are flagged (SPEC §7: flagged, not
discarded):

| run | latest wake-up ms | at s | what else |
|---|---|---|---|
| `p5_kill_v2v_s1` | 148.5 | 32.07 | supervisors in FALLBACK 0.01 s in all (section 6) |
| `p4_hog15_s2` | 80.6 | 15.83 | stalls again and again until 18 s, and 39.5 ms at 31.8 s; FALLBACK 0.39 s, dead-man braking 0.21 s (section 5) |
| `p3_black_s2` | 76.0 | 66.29 | stalls from 35 s on; FALLBACK 0.21 s, EMERGENCY 0.03 s, dead-man braking 0.38 s (section 4) |
| `p4_hog58_s2` | 50.7 | 39.52 | also 45.4 ms at 43.4 s and 27.5 ms at 71.5 s |
| `p1_acc16_s1` | 45.1 | 68.77 | |
| `p2_d400_l00_ffca_s1` | 35.9 | 12.10 | |
| `p2_d100_l30_ffca_s1` | 31.4 | 8.34 | stalls from 3 to 12 s; FALLBACK 0.04 s |
| `p1_cacc08_s3` | 31.0 | 21.31 | |
| `p2_d400_l20_s1` | 23.4 | 17.86 | |
| `p2_d400_l00_s1` | 21.7 | 18.09 | |
| `p2_d100_l30_ffzoh_s1` | 21.5 | 51.73 | stalls from 49 to 71 s |

None of them had a wake-up more than 10 ms late during the hard braking (30-33 s)
except `p4_hog15_s2` and `p5_kill_v2v_s1`, whose sections say what followed. The two
`p2_d100_l30` runs with CA and ZOH ran while another job on the host had 16
processes running at once; at our request it went down to four. The load gate did
not keep the stalls out: four of the 11 flagged runs started with the load average
below 1 (`p1_acc16_s1`, `p1_cacc08_s3`, `p5_kill_v2v_s1`, `p2_d100_l30_ffzoh_s1`).
It is the load inside WSL, checked once before each run; it does not count the
Windows side of the PC, where other programs were running.

**Stalls the flag does not see.** The flag looks at the world's physics thread, so
only at the virtual CPU that thread happens to run on. The trucks' logs show the
others: a supervisor logs a row every 10 ms, and a hole in its log is time in which
its loop did not come round. Apart from the killed truck in P5 and the load above the
supervisors in `p4_hog61`, the holes of 30 ms or more fall together with a late world
wake-up, except six, each in one truck's log while the world was on time:
`p1_cacc08_s1` (150 ms), `p1_cacc08_s2` (64 ms), `p1_acc16_s2` (46 ms),
`p2_d100_l30_s1` (42 ms), `p3_black_nosup_s1` (34 ms) and `p1_cacc08_s3` (31 ms).
The longest, in `p1_cacc08_s1` at 39.0 s, after the hard braking, was long enough
for the world's watchdog: with no command from truck 1 for 0.1 s, the world braked
it at 2 m/s² for 50 ms, until its supervisor was back. The supervisor's loop logs a
row whether its device calls succeed or time out, and no sensor read failed, so for
150 ms the loop either did not run or waited in a call whose timeout did not end the
wait. Either the host held up the virtual CPU that truck 1's supervisor was running
on, or the supervisor was waiting for a world thread on such a CPU, the case of
section 1. The logs cannot tell which.

## 9. Deviations from the SPEC

- **The truck program changed after the first measurements** (section 1). The
  targets and the experiments did not change; every experiment was run again with
  the fixed program, and the results above are from that second set only.
- **The controller's wait for the predictor is bounded by a condition variable**,
  not by a `TimerTimeout` on its `MsgSend` as SPEC §6.2 says. The bound (2 ms) is
  the same.
- **A quiet-host gate.** The first P4 runs were made while other work loaded the
  host, and their physics wake-ups came up to 300 ms late. From then on the runner
  starts a run only when the 1-minute load average inside WSL is below 8, and records
  the load at the start and the end of each run (`run.yaml`). Those first runs are
  in section 1 only. The gate did not keep stalls out (section 8).
- **An expectation that left out a period.** SPEC §5 expected FALLBACK "within
  50 ms" at load 58. By design it comes at the supervisor's first look after the
  proposal has turned 50 ms old, so up to 60 ms; it came at 59 ms (section 5). SPEC
  is left as written.
- **An expectation not put to the test.** SPEC §5 expected ACC within 0.52 s when the
  link emulator dies (P5). slm restarted it within 40 ms, before any follower's
  beacons were old enough (section 6); P3 tests that transition.
- **A health check added.** Besides SPEC §7's flag, section 8 reports holes in the
  trucks' logs, which show stalls that the flag cannot see.

## 10. Reference simulation

The same core code also runs on the host in simulated time (`sim/refsim.c`), which
we used for tuning and for the predictor's training data. Its tables are in
`experiments/summary/tables_refsim.md`. They are development numbers, not results.
