# video/: the demo film, as HyperFrames source

The 2:57 demo film of `docs/video/script.md`, made with
[HyperFrames](https://hyperframes.heygen.com) 0.10.25: every scene is an HTML page with
a GSAP timeline, and the `hyperframes` CLI seeks it frame by frame and renders an MP4
(1920×1080, 30 fps). There is no voice: the narration is on screen as captions, word
for word. Under it run a music bed and a few sound effects, each on a visible action
(see Sound).

Every moving picture is a replay of a recorded run on the QNX 8.0 guest, drawn from
`data/*.json`; the scenes compute nothing but positions on screen.

## Files

| path | what it is |
|---|---|
| `src/scenes/s00.html` … `s13.html` | the 14 scenes: markup, CSS and the GSAP timeline of each |
| `src/lib/common.css` | type, colours, captions, the layout every scene shares |
| `src/lib/road.js` | the road, trucks, mode labels, gap chart and strips drawn from a run |
| `src/lib/drive3d.js` | the same runs as a 3D scale model (Three.js r160, from jsDelivr): set, trucks, cameras, labels |
| `src/lib/scene.js` | shared helpers: replay set-up, words in, blur in and out |
| `src/captions.json` | caption groups per scene: `[start, end, text]`, seconds within the scene |
| `src/sound.json` | the sound: the music bed's sections and their order, and the effects' cues, each with its reason |
| `data/*.json` | what the replays and charts draw, exported from the runs (see Data) |
| `material/perms.txt` | what the guest printed for scene 9 (`scripts/qnx_ctl.sh perms`) |
| `material/evidence.txt` | the README's "QNX evidence" table, shortened for scene 12 |
| `tools/build.py` | fills the scenes' placeholders; writes `compositions/` and `index.html` |
| `tools/export_data.py`, `tools/export.sh` | write `data/*.json` from raw run logs |
| `tools/get_sound.sh` | copies the effects `src/sound.json` names to `assets/sfx/` |
| `SPEC.md` | the film's design: story, look, objects, the shots and their timing |
| `REVIEW.md` | what was checked and fixed before the last render |

`compositions/` and `index.html` are generated and git-ignored. Edit `src/`, then
build. HyperFrames Studio edits `compositions/` directly: such changes are lost at the
next build unless you carry them over into `src/`.

## Build, look, render

Needs Python 3.10 or later (the build uses the standard library only) and Node.js for
`npx`. In `video/`:

```bash
python tools/build.py                                  # src/ + data/ -> compositions/, index.html
npx --yes hyperframes@0.10.25 preview                  # Studio in the browser: play, scrub
npx --yes hyperframes@0.10.25 check                    # lint, runtime, layout, motion, contrast
npx --yes hyperframes@0.10.25 snapshot --at 47.2,82.5  # PNG frames at these seconds
npx --yes hyperframes@0.10.25 render --fps 30 --workers 2 -o platoon_demo.mp4
```

`npm run dev`, `npm run check` and `npm run render` run the same pinned version. Keep
the pin: another version may render differently. `HYPERFRAMES_NO_TELEMETRY=1` and
`DO_NOT_TRACK=1` turn the CLI's telemetry off. A render runs one Chrome per worker;
`--workers 2` leaves the machine usable.

`build.py` refuses to build when a scene's captions differ from its narration in
`docs/video/script.md`, when a caption group leaves its scene, or when a placeholder is
left unfilled. To change what a caption says, change the script's line too.

## Scenes

The table is `SCENES` in `tools/build.py`; start and length in seconds.

| id | start | length | scene |
|---|---|---|---|
| s00 | 0:00 | 5 | Title |
| s01 | 0:05 | 12 | The question |
| s02 | 0:17 | 20 | How it fits together |
| s03 | 0:37 | 12 | Radar only, supervisor off |
| s04 | 0:49 | 12 | Radar only, supervisor on |
| s05 | 1:01 | 18 | Radio blackout |
| s06 | 1:19 | 24 | Killing a truck's process |
| s07 | 1:43 | 12 | CPU load |
| s08 | 1:55 | 15 | A bug the supervisor caught |
| s09 | 2:10 | 11 | Who may drive a truck |
| s10 | 2:21 | 13 | Results |
| s11 | 2:34 | 10 | Link degradation |
| s12 | 2:44 | 8 | QNX evidence |
| s13 | 2:52 | 5 | End |

Each scene is a sub-composition: a `<template>` whose root has
`data-composition-id="sNN"`, and a paused timeline registered as
`window.__timelines["sNN"]`; times inside a scene start at 0. Changing a scene's
length means changing `SCENES`, the script's heading and the captions' times together.
Scenes 9 to 12 share one grey panel at the same place (96, 200, 1728×668), so the cuts
between them do not show; move it in all four or in none.

Only deterministic code: no `Date.now()`, no `Math.random()`, no network. The data is
inlined by the build for that reason (a composition may not fetch files).

## Data

`data/*.json` are committed; `tools/export_data.py` wrote them from the raw logs of
the runs, which are not in the repository (`.gitignore` keeps `experiments/runs*/`
out). Every number on screen comes from these files or from `docs/RESULTS.md`; keep it
that way rather than typing numbers into a scene. To export again you need the runs
(`platoon.experiments` on a QNX guest, and the video's own `video_kill_truck2`); the
header of `tools/export.sh` says where it looks for them.

## Sound

`src/sound.json` holds the film's sound, and `tools/build.py` turns it into `<audio>`
clips in `index.html`, so a render includes it:

- **The music bed** plays under the whole film from `assets/bgm/bed.*`, a 70 s track
  from HeyGen's catalog (`bed.track` names it and the search that found it; fetching it
  needs a HeyGen sign-in, `npx hyperframes auth login`). The track is shorter than the
  film, so the build plays its sections (`bed.sections`, cut on bar lines) in the order
  `bed.play` gives, from `bed.start`, joined by 40 ms crossfades. Each section plays at
  `bed.level` plus its `over` (dB), from its own measured loudness (`lufs`): the full
  sections 3 dB above the quiet ones, where the track has them 7 to 8 dB apart.
- **The effects** come from HyperFrames' bundled library; `tools/get_sound.sh` copies
  them to `assets/sfx/`. Each cue names its scene and its time there (`at`, or
  `replay`: a time of the run the scene replays, put through that scene's replay
  clock), the effect, its loudness over `bed.level` (`over`, dB) and why it is there. The
  build lands the file's hit (`files`, measured: where the sound starts, or a whoosh's
  peak) one frame after its picture and keeps each effect's own peak at −3 dBTP or lower.

Neither folder is in the repository: the effects are Pixabay-licensed (free to use in
the film, not to pass on as files), and a catalog track's licence may not allow
publishing it either. Without them the build leaves the sound out and says so.

Check the rendered film's sound with `npx --yes hyperframes@0.10.25 audio <film.mp4>
--json`: where the hits land, the loudness (about −16 to −14 LUFS) and the true peak
(−1 dBTP or lower).
