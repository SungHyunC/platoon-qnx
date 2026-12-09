# Review of the HyperFrames platoon film (2026-12-09)

What was checked before the render, what was fixed, and what was left as it is.

## Checks

- `hyperframes check` (0.10.25): lint, runtime, layout, motion and contrast without
  errors. Warnings left, with the reason:
  - `composition_file_too_large` (14 scenes): each scene carries its run's data inline
    (up to about 300 KiB), so that the render needs no network and no files.
  - `timeline_track_too_dense` (captions): one timed element per caption group, 45 in all.
  - `text_below_floor`: axis ticks, chart labels, the speed on each truck, provenance
    lines and the diagram's small print are 16-24 px, under the tool's 28 px floor
    for phone screens. The captions (40 px), titles (52 px) and every number the
    narration names are above it.
  - `line_unread` (scene 1 at 0:16.4): the mode labels grow and leave with the zoom
    into truck 1; that is the transition, not text to read.
  - `film_silent`: no music yet (see Open).
- `tools/build.py`: every caption group lies inside its scene; the joined captions of
  each scene equal the narration of `docs/video/script.md`; scene 13's line is on
  screen instead (the end card), as the script has it.
- The numbers on screen are computed from `data/*.json` and match `docs/RESULTS.md`:
  65 runs, 59 within the design, 0 collisions, smallest gap 9.3 m, longest unbraked
  57 ms, 12 runs inside the safe distance (at most 0.25 s, 0.79 m), 11 flagged; P2
  cells as in RESULTS section 3 (400 ms: CACC 100/38/18/4 %, smallest gap
  14.2/17.1/17.7/17.9 m); the 16 P2 cells had no time in FALLBACK, EMERGENCY or
  dead-man, so the bar's orange is radar-only ACC (`tools/export_data.py` prints this).
- Snapshots looked at: every scene at least once, the seams at 0:05, 0:17, 0:37, 1:01,
  1:19, 1:43, 1:55, 2:10, 2:21, 2:34, 2:44, 2:52, the collision (0:47.2) and the kill
  window (1:22.5, 1:28, 1:35).

## Fixed after looking

- Scene 3: the chart's "2 m" label overlapped the truck labels that follow the cursor;
  it now sits at the chart's left end (all replays).
- Scene 6: with two callouts over truck 2, the upper one's leader line crossed the
  lower text (seen in the first render, at 1:22-1:28). A callout stacked on another
  over the same truck now has no leader line of its own; leader lines are drawn under
  all callout text, which has a white halo. Rendered again after this fix.
- Scene 8: white "CACC" on blue was 4.13:1 at 18 px; now 20 px bold (large text).
  The "fixed" label moved off the first version's line.
- Scenes 2, 4, 7, 11, 12: texts shown for less time than they need to be read were
  shortened (predictor and slm boxes, the three-runs line, provenance lines) or shown
  earlier (scene 7's "outside the design", scene 11's note on the 1.6 s gap).
- Scene 7 and others without a clock: the provenance line may use the full width, so
  a command is no longer broken across two lines.
- Scene 2: truck 1's box keeps its name from the moment the camera comes out of it,
  instead of standing empty for 8 s.
- Scenes 9 to 12: the terminal's grey panel stays where it is and becomes the results'
  panel; only the text inside changes.

## Left as it is

- 1:55 and 2:10 start from a white frame for about 0.3 s (charts: a cut on white, as
  SPEC says).
- The scene 2 diagram has more small text than one viewing can read; the captions
  carry the story and a viewer can pause.

## Open

- Music: the HeyGen catalog bed needs a signed-in HeyGen account. Until then the film is
  silent. Once signed in, the bed can be added to the rendered file without
  rendering the picture again (and `tools/build.py` adds the `<audio>` element to
  `index.html` when `assets/bgm/bed.*` exists, so a later render includes it).

## Render

`platoon_demo_hf.mp4`: 177.000 s, 5,310 frames, 1920 x 1080, 30 fps, H.264 yuv420p
BT.709, 19.8 MB, no audio track (see Open). Frames of the file at 0:47.2, 1:22.5,
2:32.5 and 2:56.7 were compared with the snapshots.
