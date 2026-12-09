# Platoon: a deterministic safety supervisor for truck platooning on QNX 8.0

> **Simulation, not for real vehicles.** Four simulated trucks in one QNX 8.0 guest
> (QEMU x86_64). Every parameter is an assumption (`config/platoon.yaml`), not a
> property of a real truck, radar or radio. Nothing here is certified or validated
> for use in a vehicle.

Three trucks follow a lead truck at a 0.8 s time gap. They exchange V2V beacons so
that each can react to the one in front before its own radar sees the gap shrink
(cooperative adaptive cruise control, CACC). Narrow gaps are only safe while the
radio works, so the design question is: **what happens when it doesn't, when a
process dies, when the CPU is taken, when the learned model is wrong or late?**

The answer here is a split of responsibilities that QNX makes enforceable:

- a **deterministic supervisor** in every follower is the only code that may write
  the truck's actuator. It uses only the truck's own radar and a closed-form safe
  distance (RSS-style), never V2V and never the learned model;
- the **learned predictor** (a small MLP that estimates the predecessor's desired
  acceleration from delayed or lost beacons) runs in its own low-priority
  `SCHED_SPORADIC` process; the controller waits at most 2 ms for its answer, and it
  can only ever improve comfort, never weaken a safety check;
- the **world** (vehicle dynamics, sensors, actuators) is a resource manager that
  brakes a truck the moment the process driving it disappears.

**AI helps; deterministic code on QNX keeps the trucks apart.**

<!-- Demo video: once it is on YouTube, replace this comment with
**Demo video (2:57):** <the YouTube link>, replays of recorded runs on the QNX 8.0 guest. -->

## Results at a glance

65 runs on the QNX 8.0 guest: the experiments P1 to P5 that
[docs/SPEC.md](docs/SPEC.md) set out before we measured, all from one commit. Every
number, with what was not met, is in [docs/RESULTS.md](docs/RESULTS.md).

| target, over the 59 runs with the supervisor on and within the design | measured | met |
|---|---|---|
| S1 no collision | 0 collisions | yes |
| S2 gap at least 2 m | smallest 9.3 m | yes |
| S3 every stretch below the safe distance braked within 60 ms | longest 57 ms | yes |
| the proposal's "no time below the safe distance" | 12 runs had some, at most 0.25 s | no |

- **Radar only at the CACC gap** (P1): with the supervisor off, truck 3 ran into
  truck 2; with it on, no truck came closer than 9.3 m.
- **Radio blackout during a hard brake** (P3): every follower dropped to radar-only
  control within 0.50 s and was back in CACC 1.04 to 1.09 s after the radio.
- **Killing truck 2's process** (P5): the world braked the truck 0.6 to 0.9 ms later,
  when its connection to the actuator closed, and slm's new process drove it about
  30 ms after the kill.
- **CPU load** (P4): at priority 58 the supervisors drove every follower themselves
  for the whole load; at 61, above them and beyond the design, the world's watchdog
  braked the trucks.
- **A bug P4 found in our own design**: a 2 ms `TimerTimeout` on a `MsgSend` to the
  starved predictor did not end the wait. The supervisor kept the trucks apart; we
  fixed it and ran everything again ([RESULTS](docs/RESULTS.md) section 1,
  [codelab](docs/CODELAB.md) part 2).
- **The learned predictor** is the most accurate of four estimates offline. In the
  loop it was no better than the constant-rate estimate or a Kalman filter, and worse
  at 400 ms of beacon delay.
- **Run health**: 11 runs are flagged for host stalls of more than 20 ms (the guest is
  a virtual machine on a Windows PC); none was discarded.

## How it fits together

![Processes on the QNX guest: the world resource manager, four truck processes, the link emulator, the learned predictor and slm, with their priorities, users and messages](docs/media/architecture.png)

Every process starts as root only to attach its names, then runs as its own user:
world 810, truck *i* 820+*i*, v2vlink 830, predictor 840 (not in the platoon group).
`/dev/platoon/<i>/accel` belongs to truck *i*'s user with mode 0200, and the device
takes commands from one connection only.

The vehicle model, controller, supervisor, link model and learned predictor are
pure C11 in `core/`, compiled unchanged into the QNX programs, the host unit tests
and a host reference simulation (`sim/refsim.c`) used for tuning and for training
data.

## QNX evidence

Only what is implemented and used in the experiments.

| QNX feature | Where (file: function) | What it does here | Seen in |
|---|---|---|---|
| Resource manager (`resmgr_attach`, `iofunc_*`, `dispatch_*`) | `qnx/world/world.c`: `main`, `attach_path`, `io_read`, `io_write` | sensor and actuator devices of each truck, world status text | every run; `platoonctl status` |
| Path permissions, single writer | `world.c`: `attach_path` (0200, owner 820+*i*), `io_write` (`EBUSY`) | only truck *i*'s user may open its actuator; even root gets `EBUSY` while the truck drives it | `qnx_ctl.sh perms` |
| Connection close (`io_close_ocb`) | `world.c`: `io_close_ocb` | a killed truck brakes at once (dead-man), without waiting for the 0.1 s watchdog | P5 |
| Pulse timers (`timer_create`, `SIGEV_PULSE`, `MsgReceivePulse`, absolute time) | `qnx/common/qutil.c`: `ptimer_start`, `ptimer_wait` | 1 kHz physics, 100 Hz supervisor and controller, 20 Hz beacons | every run |
| `SCHED_FIFO` priorities | `qutil.c`: `start_fifo`, `self_fifo` | world 62 > supervisor 60 > controller 55 > beacons 50 > io-sock 21 > predictor 12 > logs 8 | P4 |
| `SCHED_SPORADIC` | `qutil.c`: `self_sporadic`; `qnx/predictor/predictor.c`: `main` | predictor at 12 for 2 ms per 10 ms, then 6 | `pidin` (12s); P4 |
| Channel without priority inheritance (`_NTO_CHF_FIXED_PRIORITY`), `name_attach` / `name_open` | `predictor.c`: `main`; `qnx/truck/truck.c`: `log_thread` | a request from a controller at 55 does not lift the predictor above a load at 15 | P4 |
| `MsgSend` bounded by `TimerTimeout` | `truck.c`: `read_sensor`, `sup_thread` | a truck's device I/O with the world is bounded at 5 ms; the world serves each call at its caller's priority (priority inheritance) | every run |
| `MsgSend` from a thread of its own, condition variable with a `CLOCK_MONOTONIC` deadline | `truck.c`: `pred_call`, `pred_thread` | the controller waits at most 2 ms for the predictor's answer, whatever the predictor does (a `TimerTimeout` on the controller's own `MsgSend` was not enough: see [RESULTS](docs/RESULTS.md), P4) | P4, P5 |
| System Launch and Monitor (`slm`) | `qnx/slm/platoon-slm.xml`; `scripts/qnx_ctl.sh` | start order world → link, predictor → trucks; restart of a component that dies, and only of it | P5 |
| Dropping root (`procmgr_ability`, `setgroups`, `setgid`, `setuid`) | `qutil.c`: `drop_privileges` | every process runs as its own user after start-up | `pidin` user column |
| UDP through `io-sock` | `truck.c`: `tx_thread`, `rx_thread`; `qnx/v2vlink/v2vlink.c`: `rx_thread`, `tx_thread` | V2V beacons through the link emulator | P2, P3, P4 |
| Priority-inheritance mutex, `CLOCK_MONOTONIC` condition variable | `v2vlink.c`: `main`, `tx_thread` | the link's delay queue | P2 |

## Build and run

You need a Linux host (tested: Ubuntu 24.04 in WSL2 on Windows 11) with KVM, QEMU
(`qemu-system-x86`), `sshpass`, gcc and Python ≥ 3.10, and your own QNX SDP 8.0
licence (myQNX account). No QNX file is part of this repository.

```sh
python3 -m venv host/.venv && host/.venv/bin/pip install -r host/requirements.txt
make -C tests all                           # core unit tests, reference simulation
host/.venv/bin/python -m pytest -q tests    # host tests

# QNX SDP 8.0 and the QEMU quick start target image, with your own licence:
# see the steps in scripts/qnx_sdp_install.sh (login, qsc, license, mirror, sdp, image)

# the guest: on libvirt's bridge (default), or without root on QEMU's own network
echo PLATOON_NET=user >> .platoon.env       # optional
scripts/run_qnx_vm.sh start
scripts/deploy_qnx.sh                       # qcc build, copy to /data/platoon
scripts/qnx_ctl.sh start                    # slm starts the platoon
scripts/qnx_ctl.sh status                   # devices, users, slm's view
scripts/qnx_ctl.sh threads                  # every thread with policy and priority
scripts/qnx_ctl.sh perms                    # truck 1's actuator: other users, root
scripts/qnx_ctl.sh stop

# one run on the guest, with any parameter changed
PYTHONPATH=host host/.venv/bin/python -m platoon.qnx myrun --set v2v.delay_s=0.2
# the experiments of docs/SPEC.md, their tables and figures
PYTHONPATH=host host/.venv/bin/python -m platoon.experiments run P1
PYTHONPATH=host host/.venv/bin/python -m platoon.report tables
PYTHONPATH=host host/.venv/bin/python -m platoon.report figures
```

## Codelab

[docs/CODELAB.md](docs/CODELAB.md) takes two pieces of this project apart, each in
one C file that you build and try on a QNX 8.0 target without the rest:

- **A dead-man actuator**: a resource manager that one process drives, and that puts
  its device into a safe state the moment that process dies or goes silent
  ([`codelab/deadman.c`](codelab/deadman.c)).
- **A wait that stays bounded**: how long a `MsgSend()` with a `TimerTimeout()` really
  waits when the server gets no CPU, and a wait whose bound does not depend on the
  server ([`qnx/tools/replytimeout.c`](qnx/tools/replytimeout.c)).

## Assumptions and limitations

- One lane, longitudinal only. Vehicle: first-order actuator lag 0.5 s, braking
  limits 4.0 / 4.5 / 4.5 / 5.0 m/s² (lead first). Radar: 20 Hz with Gaussian
  noise, perfect detection. All values are assumptions for a plausible heavy truck.
- The radio is an emulator (`v2vlink`): fixed delay plus jitter, independent or
  bursty (Gilbert-Elliott) loss, blackouts. No real V2V stack (DSRC, C-V2X).
- The learned predictor is trained on simulated drive cycles only.
- The guest runs under KVM inside WSL2. Its virtual CPUs can be held up by the host:
  the world counts and logs every late physics wake-up, and runs with a wake-up more
  than 20 ms late are flagged (docs/SPEC.md §7). Stalls of the other virtual CPUs
  show only as holes in the trucks' logs (docs/RESULTS.md §8). Times measured here
  describe this setup, are compared only with each other, and are not measurements
  of QNX.
- No claim about fuel or drag: nothing here measures them.

## Code reused from SpotOn

Some files come from the same author's earlier QNX project, SpotOn Drone, and say
so in their headers: `core/conf.[ch]` (names and limits changed),
`qnx/common/lockfree.h` and `tests/test_lockfree.c` (unchanged apart from
comments), parts of `qnx/common/qutil.[ch]` (`mono_ns`, `logmsg`, `parse_ids`,
`drop_privileges`, `fifo_attr`, `self_fifo`), `qnx/tools/cpuhog.c` (comment
changed), and the guest scripts `scripts/run_qnx_vm.sh`, `qnx_env.sh`,
`qnx_sdp_install.sh` and `dupcheck.sh`. The resource manager in
`qnx/world/world.c` follows the pattern of SpotOn's boom device; its code is new.
Everything else was written for this project.

## Repository

| Path | What |
|---|---|
| `core/` | pure C11: vehicle, sensors, CACC, supervisor, link model, estimators, MLP |
| `qnx/` | the QNX programs (`world`, `truck`, `v2vlink`, `predictor`, `platoonctl`, `cpuhog`, `replytimeout`) and the slm file |
| `codelab/`, `docs/CODELAB.md` | the codelab: a dead-man actuator, and a wait that stays bounded |
| `sim/refsim.c` | host reference simulation (same core, simulated time) |
| `host/platoon/` | configuration, scenarios, run logs, metrics, predictor training, experiment runner, report |
| `config/platoon.yaml` | every parameter, each an assumption |
| `docs/SPEC.md` | targets and experiments, written before the measurements |
| `docs/RESULTS.md` | what the measurements showed, met or not |
| `experiments/summary/` | per-run summaries (raw logs are not committed); `set1/`: the first set's |
| `docs/video/script.md` | the demo video's scenes, pictures and narration |
| `video/` | the demo video as HyperFrames source: scenes, run data, build and render (`video/README.md`) |
| `tests/` | host tests of the core and the Python tools |

## References

- J. Ploeg, B. T. M. Scheepers, E. van Nunen, N. van de Wouw, H. Nijmeijer, "Design
  and experimental evaluation of cooperative adaptive cruise control", 14th IEEE
  ITSC, 2011.
- S. Shalev-Shwartz, S. Shammah, A. Shashua, "On a formal model of safe and scalable
  self-driving cars", arXiv:1708.06374, 2017.

## License

MIT, see `LICENSE`.
