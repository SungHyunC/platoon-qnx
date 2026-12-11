# Demo video: script

2:57, 1920×1080, 30 fps. A synthetic voice reads the narration below (ElevenLabs
text-to-speech, the voice River, made with `video/tools/make_voice.py`), and the
subtitles show it word for word. Under it run a music bed, lower while the voice
speaks, and a few sound effects, each on an action on screen (`video/src/sound.json`).

Every moving picture is a **replay of a recorded run on the QNX 8.0 guest**, drawn
from that run's logs as a 3D scale model by `video/` (the scenery and the trucks' shape
are illustration); each frame says so and names the run. The terminal text was printed by the guest (`scripts/qnx_ctl.sh`) and is shown
as captured. The numbers said in the narration come from docs/RESULTS.md, not from
the one run on screen.

Scene headings: number · start · title (length). Lines starting with `>` are the
narration.

## 0 · 0:00 · Title (5 s)

Picture: the title over the platoon of `p1_cacc08_s1`, seen from in front of the lead.

```card
Platoon
A deterministic safety supervisor for truck platooning on QNX 8.0
(simulation, not for real vehicles; the scenery is illustration)
```

## 1 · 0:05 · The question (12 s)

Picture: replay of `p1_cacc08_s1`, 27-39 s: CACC at a 0.8 s time gap while the lead
brakes at 4 m/s².

> Four simulated trucks drive 0.8 seconds apart. Radio beacons let each one brake as
> soon as the truck ahead does. What keeps them apart when something fails?

## 2 · 0:17 · How it fits together (20 s)

Picture: the processes of `docs/media/architecture.png` as a few large blocks.

> Everything runs on one QNX 8.0 guest. The world process simulates the trucks and
> owns their actuators as a resource manager. In each truck, only the supervisor may
> write the actuator, using its own radar and a closed-form safe distance. The learned
> predictor only advises, at low priority.

## 3 · 0:37 · Radar only, supervisor off (12 s)

Picture: replay of `p1_acc08_nosup_s1`, 29-41 s.

> Without the radio, radar-only control at the same 0.8 second gap is not enough.
> With the supervisor switched off, truck 3 runs into truck 2.

## 4 · 0:49 · Radar only, supervisor on (12 s)

Picture: replay of `p1_acc08_s2`, 28-40 s (of the three runs, the one whose gap came
closest to the safe distance).

> The same drive with the supervisor on: it brakes whenever the gap falls inside its
> safe distance. In all three runs, no collision.

## 5 · 1:01 · Radio blackout (18 s)

Picture: replay of `p3_black_s1`, 26-37.35 s; 29.45-30.05 s slowed down 6 times and
30.05-33.7 s twice.

> Now CACC with a three second radio blackout during the hard braking. Each follower
> sees its beacons go stale and drops to radar-only control within half a second,
> then returns to CACC about a second after the radio does.

## 6 · 1:19 · Killing a truck's process (24 s)

Picture: replay of `video_kill_truck2`, a run made for the video with the settings of
`p5_kill_truck2` (seed 2) and `platoonctl watch` printing on the guest, 27-40.24 s;
29.999-30.034 s slowed down 200 times and 30.034-31.3 s 4 times.

> We send SIGKILL to truck 2's process at 30 seconds. Its connection to the actuator
> closes, and the world brakes the truck within a millisecond. slm starts a new
> process, which drives within 30 milliseconds of the kill: first on radar, then with
> beacons again.

## 7 · 1:43 · CPU load (12 s)

Picture: the data of `docs/media/p4_modes_qnx.png` beside the guest's priorities.

> A busy loop on all four CPUs at priority 58 does not reach the supervisor at 60. At
> 61, above it, it does: outside the design, and shown on purpose.

## 8 · 1:55 · A bug the supervisor caught (15 s)

Picture: the data of `docs/media/p4_timeout_qnx.png`: the age of each controller's latest
proposal in `p4_hog15_s1`, the first version against the fixed one.

> Our first version had a bug: under load, a controller's call to the starved
> predictor hung for 20 seconds despite its 2 ms timeout. The supervisor drove that
> truck itself. We fixed it and reran everything.

## 9 · 2:10 · Who may drive a truck (11 s)

Picture: `scripts/qnx_ctl.sh perms`,
as printed by the guest.

> Truck 1's actuator belongs to truck 1's user and is write-only. Another user gets
> permission denied; even root gets busy while truck 1 holds it.

## 10 · 2:21 · Results (13 s)

Picture: the numbers of docs/RESULTS.md.

```card
Results: 65 runs on the QNX 8.0 guest
59 runs with the supervisor on:
no collision; smallest gap 9.3 m (target 2 m)
inside the safe distance: braked within 57 ms (target 60 ms)
not met: 12 of them spent time inside it (at most 0.25 s)
supervisor off, radar only at 0.8 s: one collision
11 runs flagged for host stalls; none discarded
```

> In 59 runs with the supervisor on: no collision, and every stretch inside the safe
> distance was braked within 60 milliseconds. Twelve runs still spent some time
> inside it.

## 11 · 2:34 · Link degradation (10 s)

Picture: the data of `docs/media/p2_grid_qnx.png`.

> Late or lost beacons: the trucks stay apart. At 400 milliseconds with loss, they
> fall back to radar only, at twice the gap.

## 12 · 2:44 · QNX evidence (8 s)

Picture: seven rows of the README's QNX evidence table, and one line naming the other six.

> Every QNX feature used here is in the README, with the file and the function where
> it is used.

## 13 · 2:52 · End (5 s)

Picture: the end card over the platoon of `p1_cacc08_s1`, seen from behind.

```card
AI helps; deterministic code on QNX keeps the trucks apart.
github.com/SungHyunC/platoon-qnx · MIT licence
(simulation, not for real vehicles)
```

> AI helps; deterministic code on QNX keeps the trucks apart.
