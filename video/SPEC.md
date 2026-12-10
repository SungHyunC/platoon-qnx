# Platoon demo video in HyperFrames: SPEC

The script is the repository's `docs/video/script.md` (narration, scene order and
times), followed as written: no new claims. The narration is shown as captions, word
for word; there is no voice. Music: a HeyGen catalog bed, if the account is signed in;
otherwise silent.

GOAL: a judge who watches once understands that on QNX 8.0 a deterministic supervisor
and a dead-man actuator keep four simulated trucks apart when the radio, a process,
the CPU or the learned model fails, and believes it because every moving picture is
drawn from a recorded run on the QNX guest.

OUTPUT: HyperFrames 0.10.25, 1920 x 1080, 30 fps, H.264.

TIME: 177 s x 30 = 5,310 frames; 14 scenes at the script's times
(0, 5, 17, 37, 49, 61, 79, 103, 115, 130, 141, 154, 164, 172 s).

## Source of every picture

- Replays (scenes 0, 1, 3, 4, 5, 6, 13): drawn in SVG from the run's logs, exported by
  `tools/export_data.py` with the repository's own code (`platoon.figures._states`,
  `_true`, `platoon.replay.read_term`): positions, speeds and gaps at 100 Hz (linear
  between rows), what drives each follower (supervisor mode, or the world's dead-man
  braking), the true safe distance `d_safe` (same formula as the supervisor), the
  supervisor's brake override (`cause & GAP_BRAKE`), every beacon from the truck ahead
  with its fate (`v2v.csv`), the events, and the guest's terminal lines (`fault*.log`).
  Each frame names the run and says it is a replay, not a screen recording.
- Display conventions, not data: a beacon is drawn as a dot that leaves the sender at
  its logged send time and travels the arc in 0.15 s of scenario time (the logged delay
  is about 20 ms); trucks are drawn 58 px wide, about 5 m at the road's scale of about
  11 px per metre (twice a real truck's width), so their labels fit; lengths and gaps are
  to scale. Some replays run slower than real time in a stated window (scenes 5 and 6);
  the clock shows scenario time and "replay N× slower" while it does.
- Charts: `p4modes` (modes of runs p4_hog15/40/58/61_s1), `p4timeout` (proposal age,
  first set and second set of p4_hog15_s1, largest value per 0.1 s), `summary`
  (one row per run from `experiments/summary/p*_qnx.json`).
- Terminal text: `material/*.txt`, as the guest printed it.

## LOOK

Night highway (redesign branch). The road at night and its signage: a dark ground, the
lane markings and an amber edge line, sign-like condensed titles.

- Ground `#0f1216`; ink `#eef1f3`; ink-2 `#9aa4ad`; rules `#3a424b`; grid `#252b32`;
  panel `#191e24`; box surface `#151a1f`; text on a mode-coloured fill `#14181c`.
- Road: asphalt `#262c33`, 150 px high; lane dashes white 70 %; edge lines amber
  `#f2b134` 70 %, 3 px. Amber is also the bar before every title and the busy loop.
- What drives a follower: unchanged, so the film matches the repository's figures: CACC
  `#257de0`, ACC `#f47230`, FALLBACK `#00b894`, EMERGENCY `#f2a600`, dead-man `#ee7fac`;
  lead `#c9ced4`. Red `#ff5a67` (lighter than the figures' `#d7263d`, to read on the dark
  ground) only for the collision, the brake override and "not met".
- Type: Oswald 600 titles 56 px (+1 % tracking) behind an 8 px amber bar; the name on the
  title card Oswald 700 164 px, upper case; Roboto 400/500 body; IBM Plex Mono 500 for
  numbers, clock and terminal. Captions Roboto 500 40 px, ink on the ground.
- Flat: no shadows, glows, gradients or grain.
- BANNED: white grounds, blur-only swaps, fade-and-slide-up entrances.

## OBJECTS

- Truck, seen from above: the run's `truck.length_m` (16.5 m), the cab its front 2.4 m,
  filled with its mode colour; number and speed in white on the trailer; brake lights
  (two red marks at the rear) while it decelerates faster than 1 m/s²; a 4 px red outline
  while its supervisor's brake override is on, or at contact.
- What drives each truck is also written under the road beneath it (CACC, ACC, FALLBACK,
  DEAD-MAN, LEAD); the lead's label reads "BRAKES x m/s²" while it brakes.
- Safe distance: a hatched band (white stripes at 45°) on the road ahead of each
  follower, `d_safe` long, ending in a dashed line; red `#ff4d5e` 60 % while the truck
  ahead is inside it.
- Radio link: an arc over each gap, from the truck ahead to the truck behind; one dot
  per logged beacon; a lost beacon fades halfway; the arc turns dashed and grey while
  the follower's newest beacon is older than 0.5 s.
- Gap bracket under each gap with its length in metres.
- QNX guest (diagram): a box with the processes, priorities and the actuator path.
- Priority ladder (scene 7): the guest's priorities 62 to 8 as a vertical scale; the
  load is a bar that moves up it.
- Terminal: `#f4f4f4` panel, 12 px radius, IBM Plex Mono 19-24 px, `$`/`#` prompts kept.
- One dot per run (scene 10). Scenes 9 to 12 share one panel, x 96-1824, y 200-868.

## MOTION

- Replays move by the data; nothing else moves on top of them except callouts.
- Enter: `expo.out` 0.5 s; move: `power2.inOut`; exit: `power3.in` 0.25 s.
- Titles: per word from the rules grey `#3a424b` to ink in 0.16 s, 0.08 s apart, no blur and
  no move; then still until they leave.
- Everything moves with the traffic (left to right): an element arrives from 56 px to the
  left (`expo.out`, at least 0.3 s, blur 8 px to 0) and leaves 56 px to the right
  (`power3.in`); an entering block comes from 40 px to the left.
- Diagram parts and chart rows appear when the caption names them.
- Seams: replay to replay, the trucks leave to the right and arrive from the left on the same road; question to diagram,
  the camera pushes into truck 1 and its body floods the frame (0.7 s); diagram to
  replay, the guest box shrinks back to the road (0.5 s); charts, a hard cut on the dark ground
  with the next title arriving; terminal to results to grid to evidence, the panel
  carries across; evidence to end card, the panel leaves and the road returns.

## SHOTS

| # | time | picture | hero move | reads |
|---|---|---|---|---|
| 0 | 0:00 | title over the platoon (p1_cacc08_s1, 14-19 s) | trucks drive | Platoon / subtitle / simulation, not for real vehicles |
| 1 | 0:05 | replay p1_cacc08_s1 27-39 s | lead brakes at 4 m/s², beacons flow | callouts "beacon", "safe distance" |
| 2 | 0:17 | QNX guest diagram | grows part by part with the captions | world, trucks, supervisor, predictor |
| 3 | 0:37 | replay p1_acc08_nosup_s1 29-41 s | truck 3 runs into truck 2 at 39.0 s | COLLISION |
| 4 | 0:49 | replay p1_acc08_s2 28-40 s | supervisor brakes (red outline) | no collision |
| 5 | 1:01 | replay p3_black_s1 26.0-37.35 s, 29.45-30.05 s 6x slower, 30.05-33.7 s 2x slower | arcs go dashed, trucks turn orange, then blue | ACC within 0.5 s, back in ~1 s |
| 6 | 1:19 | replay video_kill_truck2 27-40.24 s, 29.999-30.034 s 200x slower, 30.034-31.3 s 4x slower | truck 2 pink, then orange, then blue; terminal lines | dead-man +0.8 ms, new process +29.8 ms |
| 7 | 1:43 | priority ladder + mode strips of P4 | load bar climbs 15, 40, 58, 61 | 58: supervisor drives; 61: outside the design |
| 8 | 1:55 | proposal age, log scale, before/after | truck 1's line climbs to 20 s, then the fix flattens it | 2 ms timeout, hung 20 s |
| 9 | 2:10 | terminal: perms on the guest | lines typed | write-only, Permission denied, Resource busy |
| 10 | 2:21 | one dot per run, by experiment | rings land on 12 dots | 0 collisions, 57 ms, 12 not met |
| 11 | 2:34 | P2 grid: CACC share per delay x loss | the 400 ms row turns orange | radar only at twice the gap |
| 12 | 2:44 | QNX features and where they are used | rows arrive | README |
| 13 | 2:52 | end card over the platoon (p1_cacc08_s1, 56-61 s) | trucks drive on | the claim, repo, MIT |

BANNED: a dark void ground; glow, particles, gradients, glass; cream paper with a serif;
three cards or a KPI grid; everything centred; fade-and-slide-up as the only entrance;
decorative corner labels, frame borders or HUD; text that moves while read; a logo
docked in a corner; anything drawn that the logs do not say.

QA: one frame per scene at its middle; 0:47 (collision, 39.0 s scenario); 1:22-1:34
(kill at 1:22.2, dead-man 1:22.4, new process 1:28.0, CACC again 1:33.1; terminal lines
30.002 / 30.029 / 30.032); the seams at 0:17, 0:37, 1:43, 2:21; every caption readable
at 360 px wide; first frame not empty; length 177.0 s at 1920 x 1080.
