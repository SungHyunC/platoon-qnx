# video/: the demo film, as HyperFrames source

The 2:57 demo film of `docs/video/script.md`, made with
[HyperFrames](https://hyperframes.heygen.com) 0.10.25: every scene is an HTML page with
a GSAP timeline, and the `hyperframes` CLI seeks it frame by frame and renders an MP4
(1920×1080, 30 fps). A synthetic voice reads the narration (see Voice), and the
captions show it word for word, timed to the voice. Under it run a music bed, turned
down while the voice speaks, and a few sound effects, each on a visible action (see
Sound).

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
| `src/captions.json` | caption groups per scene: `[start, end, text]`, seconds within the scene; `tools/make_voice.py` writes the times |
| `src/voice.json` | the narration as the voice says it, where each sentence starts, and the voice's settings |
| `src/sound.json` | the sound: the voice's level and the bed's ducking, the music bed's sections and their order, and the effects' cues, each with its reason |
| `data/*.json` | what the replays and charts draw, exported from the runs (see Data) |
| `data/voice.json` | where each scene's narration starts, its loudness and peak, and the times of its sentences and words |
| `assets/voice/s01.wav` … `s13.wav` | the narration, one file per scene (24 kHz mono) |
| `material/perms.txt` | what the guest printed for scene 9 (`scripts/qnx_ctl.sh perms`) |
| `material/evidence.txt` | the README's "QNX evidence" table, shortened for scene 12 |
| `tools/build.py` | fills the scenes' placeholders; writes `compositions/` and `index.html` |
| `tools/export_data.py`, `tools/export.sh` | write `data/*.json` from raw run logs |
| `tools/get_sound.sh` | copies the effects `src/sound.json` names to `assets/sfx/` |
| `tools/make_voice.py` | speaks `src/voice.json`; writes `assets/voice/`, `data/voice.json` and the captions' times |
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

`data/*.json` are committed; `tools/export_data.py` wrote them (all but `voice.json`,
see Voice) from the raw logs of the runs, which are not in the repository (`.gitignore` keeps `experiments/runs*/`
out). Every number on screen comes from these files or from `docs/RESULTS.md`; keep it
that way rather than typing numbers into a scene. To export again you need the runs
(`platoon.experiments` on a QNX guest, and the video's own `video_kill_truck2`); the
header of `tools/export.sh` says where it looks for them.

## Voice

The narration is spoken by [ElevenLabs](https://elevenlabs.io)' text-to-speech API, with
the model `eleven_v4` and the premade voice River ("Relaxed, Neutral, Informative"), made
by `tools/make_voice.py` on a paid ElevenLabs plan. Nobody recorded it. `src/voice.json`
holds each caption as the voice should say it (`Q N X`, `C-A-C-C`, `sig kill`), the time in
its scene where each sentence should start (`at`: where its picture comes), and the
settings: the engine, model, voice and voice settings, the first `seed`, the `tempo`, the
pause between sentences, the loudness and the peak.

Each sentence is sent with the sentences before and after it in its scene, so it is said
as part of them. For each sentence the script makes takes with seeds `seed`, `seed` + 1, …
and keeps the first in which Whisper (large-v3 turbo) hears the caption's words, before and
after processing, or the closest after `tries` takes (compressed, set to −16 LUFS and
limited to −2.5 dBTP). It finds every word with torchaudio's MMS_FA aligner, places the
sentences in their scene (each at its `at`, or a pause after the one before), and times the
captions to the words. The voice keeps its own pace (`tempo` 1); a scene whose sentences
would not fit is spoken a little faster with ffmpeg's rubberband, at most at `tempo_max`.
Last it runs Whisper over each whole scene file and says where it hears other words.

```bash
ELEVENLABS_API_KEY=... <python> tools/make_voice.py [scene ...]   # then tools/build.py
```

It needs an ElevenLabs API key with access to text to speech (the film's sentences come
to about 2,250 characters; retakes and the tight scenes' extra takes add to that), a
Python with PyTorch (CUDA), torchaudio, transformers, librosa, soundfile, scipy and
pyloudnorm, and ffmpeg with the `rubberband` filter on the PATH. Whisper and the aligner
download on first use (Hugging Face, and PyTorch's site for the aligner); takes are
cached in `.media/voice/`, which is git-ignored, so a second run only places them again.
The script can also use [Chatterbox](https://github.com/resemble-ai/chatterbox) (Resemble
AI, MIT licence) on the same computer instead (`"engine": "chatterbox"`, with
`chatterbox-tts` 0.1.7 and its settings `exaggeration`, `cfg_weight` and `temperature`);
the film's first narration was made that way. To change a line, change it in
`docs/video/script.md`, `src/captions.json` and, as spoken, in `src/voice.json`, then run
`make_voice.py` for that scene and build.

## Sound

`src/sound.json` holds the film's sound, and `tools/build.py` turns it into `<audio>`
clips in `index.html`, so a render includes it:

- **The voice** plays the files in `assets/voice/` from where `data/voice.json` puts
  them, at `voice.level` (−16 LUFS). The build sets each file from its measured
  loudness and counts the 3 dB a mono file gains when it plays on both channels.
- **The music bed** plays under the whole film from `assets/bgm/bed.*`, a 70 s track
  from HeyGen's catalog (`bed.track` names it and the search that found it; fetching it
  needs a HeyGen sign-in, `npx hyperframes auth login`). The track is shorter than the
  film, so the build plays its sections (`bed.sections`, cut on bar lines) in the order
  `bed.play` gives, from `bed.start`, joined by 40 ms crossfades. Each section plays at
  `bed.level` plus its `over` (dB), from its own measured loudness (`lufs`): the full
  sections 3 dB above the quiet ones, where the track has them 7 to 8 dB apart. While
  the voice speaks the bed is `voice.duck` dB (−10) lower: it goes down `voice.down` s
  before a sentence and comes back up `voice.up` s after one, and stays down across
  pauses shorter than `voice.gap` s. The build writes this as a volume lane
  (`data-automation`) on each bed clip and prints where the bed comes up.
- **The effects** come from HyperFrames' bundled library; `tools/get_sound.sh` copies
  them to `assets/sfx/`. Each cue names its scene and its time there (`at`, or
  `replay`: a time of the run the scene replays, put through that scene's replay
  clock), the effect, its loudness in dB over `sfx_level` (`over`; `sfx_level` sits 5 dB
  under the voice) and why it is there. The build lands the file's hit (`files`,
  measured: where the sound starts, or a whoosh's peak) one frame after its picture and
  keeps each effect's own peak at −4 dBTP or lower.

`assets/bgm/` and `assets/sfx/` are not in the repository (`assets/voice/` is): the
effects are Pixabay-licensed (free to use in the film, not to pass on as files), and a
catalog track's licence may not allow publishing it either. Without them the build
leaves the bed and the effects out and says so.

Check the rendered film's sound with `npx --yes hyperframes@0.10.25 audio <film.mp4>
--json`: where the hits land, the loudness (about −16 to −14 LUFS) and the true peak
(−1 dBTP or lower).
