# Review of the HyperFrames platoon film (2026-12-11, the 3D version)

What was checked before the render, what was fixed, and what was left as it is.

## Checks

- `hyperframes check` (0.10.25): no errors. Warnings left, with the reason:
  - `composition_file_too_large` (14 scenes): each scene carries its run's data inline.
    The render loads only GSAP and Three.js, from jsDelivr.
  - `timeline_track_too_dense` (captions): one timed element per caption group, 45 in all.
  - `text_below_floor`: axis ticks, chart labels, terminals and source lines are 16-24 px,
    under the tool's 28 px floor for phone screens. Captions are 40 px.
  - `gsap_repeated_fromto_without_baseline`: entrance and exit of one element, each with
    its own start values; the exits do not render before their time.
  - `console_warning`: Three.js r160 announces the end of its script build; it is pinned.
- `tools/build.py`: every caption group lies inside its scene; the joined captions of
  each scene equal the narration of `docs/video/script.md`; scene 13's line is on
  screen instead (the end card), as the script has it.
- The numbers on screen are computed from `data/*.json` and match `docs/RESULTS.md`:
  65 runs, 59 within the design, 0 collisions, smallest gap 9.3 m, longest unbraked
  57 ms, 12 runs inside the safe distance (at most 0.25 s, 0.79 m), 11 flagged; P2
  cells as in RESULTS section 3 (400 ms: CACC 100/38/18/4 %, smallest gap
  14.2/17.1/17.7/17.9 m); the 16 P2 cells had no time in FALLBACK, EMERGENCY or
  dead-man, so the bar's orange is radar-only ACC (`tools/export_data.py` prints this).
- The 3D replays read the same `data/*.json` as the flat ones did, through `road.js`'s own
  helpers (time, interpolation, modes); the tags and gaps are written from them, not typed.
- Frames looked at: one every 3 s over the whole film, and both sides of every seam.
- Sound, measured but not listened to: `tools/build.py` places every effect from its cue
  (a scene time, or a run time put through the scene's replay clock), and in the rendered
  file each of the 28 hits sits within 8 ms of where it was placed, one frame after its
  picture (a 5 ms loudness scan of the film's audio). Without the bed the film measures
  −16.8 LUFS integrated and −2.8 dBTP true peak, with no clipping.

## Fixed after looking

- Cameras: the trucks were hidden behind the title cards; every camera was framed again.
- Scenes 3 and 13: tags and chart stood outside the iris while it opened; they now wait.
- Scene 5: a truck's note ran off the left edge; notes stay inside the frame. Truck 3 still
  stood at the left edge, where tags and notes are hidden, so its "radar only" note was up
  for 1.4 s while the other two stayed 6 s. The camera now stands centred on the platoon and
  farther back: all four trucks and their notes stay in the picture for the whole scene.
- Scenes 0 and 1: nothing on screen said what is illustration. The title card now says
  "the scenery is illustration", and scene 1's source line ends "simulated trucks and
  illustrated scenery, not a screen recording" (the flat film said "simulated trucks, not
  a screen recording" there).
- Scene 12 (review of #1): the seven rows are shorter than the README's, and the source
  line now says "shortened". The line under the table listed five of the six other
  features as if it were all of them; it now says "among them".
- Sound, found by measuring the first render with effects: each file was placed by its
  loudest sample. The two impacts are low booms that hold their level for two seconds, so
  the end card's boom began two seconds early, still in scene 12. The error tone, two
  beeps, came 0.1 s early, and glitch-1 had faint static before its burst. Each file's
  hit is now where its sound starts (a whoosh's peak for the two whooshes), and glitch-1
  starts at its burst.

## Left as it is

- Lost beacons are not drawn: the arc's dots stop and the arc fades when they are stale.
- Some hard cuts between 3D scenes (0:49, 1:01, 1:19): each changes the camera and the run.

## Open

- Music: the HeyGen catalog bed needs a signed-in HeyGen account. Until then the film has
  the effects only. With the track in `assets/bgm/` and its loudness in `src/sound.json`,
  `tools/build.py` puts it under the effects and the next render includes it.

## Render

`hyperframes render --fps 30 --workers 2`: 177.000 s, 5,310 frames, 1920 x 1080, H.264, AAC
48 kHz stereo (the effects; the bed once it is in, see Open), about 56 MB; 3.5 minutes on a
desktop with a hardware GPU. The picture is the previous render's except scene 12's two
lines: 4,210 frames are identical, and the other differences outside scene 12 are slight,
in stretches of the 3D scenes (PSNR 49.8 dB or more).
