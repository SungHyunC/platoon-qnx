# Platoon demo video in HyperFrames: SPEC

The script is the repository's `docs/video/script.md` (narration, scene order and
times), followed as written: no new claims. A synthetic voice (Chatterbox, see README:
Voice) reads the narration, each sentence where its picture comes, and captions show it
word for word, timed to the voice. Sound (`src/sound.json`): the voice at -16 LUFS; a
music bed from HeyGen's catalog under the whole film, its quiet and full sections placed
on the story, 10 dB lower while the voice speaks; and a few effects from HyperFrames'
library, under the voice, each on an action on screen; no effect without a cause in the
picture.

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

A scale model on a table: sand ground, matte trucks, low trees, soft sun; white cards.

- Ground `#e9e4da` (sky, fog, flat pages), model ground `#d3cdb9`, asphalt `#4a4d52`,
  trees `#8c9a78`; ink `#191919`, ink-2 `#4d4a44`; cards white, radius 14 px; terminals `#16181b`.
- What drives a follower colours the whole truck, as in the repository's figures: CACC
  `#257de0`, ACC `#f47230`, FALLBACK `#00b894`, EMERGENCY `#f2a600`, dead-man `#ee7fac`; lead
  `#c9ced4`. Red `#d7263d` only for a collision, the brake override, the load and "not met".
- Type: Outfit 700 for titles (68-72 px; the name 190 px); Roboto 400/500/700 body; IBM Plex
  Mono for numbers and terminals. Captions Roboto 500 40 px on a white card.
- BANNED: textures and models from elsewhere, bloom, tilted charts or terminals.

## OBJECTS (3D scenes, `src/lib/drive3d.js`)

- Trucks to scale along the road (16.5 m, cab 2.4 m); the ground moves with the lead's logged
  distance. Trees are seeded by their place on the road, so any frame can be drawn alone.
- Over each truck a tag (number, speed, mode); beside the road each gap in metres.
- Safe distance: white stripes on the road ahead of a follower; red while the truck ahead is
  inside it. Radio: an arc from the truck ahead with one dot per logged beacon; faint while the
  newest beacon is older than 0.5 s. Brake lights over 1 m/s²; a red shell for the override or contact.
- Text, charts and terminals are flat over the picture and never tilt. The source of every
  replay stands at the foot of the frame.

## MOTION

- Every 3D scene has its own camera (`plqCam`, quintic ease between keys): 0 in front of the
  lead; 1 along the platoon, then a dive into truck 1's side; 3 from behind down to the gap that
  closes; 4 from above to the truck that brakes; 5 beside, while the light goes out with the
  radio; 6 round truck 2 while time is slowed; 13 behind, as the platoon drives off.
- Seams: 1 to 2, truck 1's blue fills the frame and shrinks to its box; 2 to 3, the page drops
  away and the road opens (iris); 3 to 6, hard cuts between cameras; 6 to 7, the iris closes;
  9 to 10, the terminal turns white and becomes the results' page; 12 to 13, the iris opens.

## SHOTS

| # | time | picture | hero move | reads |
|---|---|---|---|---|
| 0 | 0:00 | title over the platoon (p1_cacc08_s1, 14-19 s) | trucks drive | Platoon / subtitle / simulation, not for real vehicles; the scenery is illustration |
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
at 360 px wide; each scene's narration ends inside its scene and its captions show
while it says them; first frame not empty; length 177.0 s at 1920 x 1080.
