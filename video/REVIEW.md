# Review of the HyperFrames platoon film (2026-12-11, the 3D version with the ElevenLabs voice; no music since 2026-12-12)

What was checked before the render, what was fixed, and what was left as it is.

## No music (2026-12-12)

The track from HeyGen's music catalog that played under the film is out, and nothing
replaces it: HyperFrames' documentation and the track's metadata name no licence for it,
and the hackathon's rules allow copyrighted music in the video only with permission
(README: Sound). Only `src/sound.json` and `tools/build.py` changed, and the built
`index.html` differs from the one before only by the 11 bed clips. The effects stay: they
are Pixabay's, under the Pixabay Content License, which allows them in a film
(HyperFrames' `CREDITS.md`).

Checked on this render against the one with the bed (https://youtu.be/_3182ARMpJo):

- Picture: 4,803 of the 5,310 frames are bit-identical. The others, in the 3D scenes,
  differ by GPU noise only: PSNR 50.0 dB or more, 62.4 dB on average.
- Sound: in the 8 stretches (20.3 s in all) where neither the voice nor an effect plays,
  the film is digital silence; the render with the bed had it there at −22.7 to
  −35.1 dBFS. The longest runs 6.3 s, from 1:36 to 1:43, while the replay of the process
  kill goes on after its narration.
- Whisper (large-v3 turbo) hears the narration of all 13 scenes in the film's own sound.
- −16.0 LUFS integrated, 3.0 LU loudness range, −2.1 dBTP true peak.

## Checks

- `hyperframes check` (0.10.25): no errors, and none in its audio checks. Warnings left,
  with the reason:
  - `composition_file_too_large` (14 scenes): each scene carries its run's data inline.
    The render loads only GSAP and Three.js, from jsDelivr.
  - `timeline_track_too_dense` (captions): one timed element per caption group, 45 in all.
  - `text_below_floor`: axis ticks, chart labels, the trucks' tags, terminals and source
    lines are 15-24 px, under the tool's 28 px floor for phone screens. Captions are 40 px.
  - `gsap_repeated_fromto_without_baseline`: entrance and exit of one element, each with
    its own start values; the exits do not render before their time.
  - `console_warning`: Three.js r160 announces the end of its script build; it is pinned.
  - `line_unread`, the end card's line "on screen 2.06 s": frames of this render at 173.2,
    174.0, 174.9, 175.8 and 176.8 s all show the whole line, which is in from 173.1 s, so
    it stands 3.9 s. The check gave the same warning with the first voice, and none before
    the voice; scene 13 has not changed.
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
- Frames looked at: one every 3 s over the whole film, and both sides of every seam
  (the picture of the version before the voice; the scenes have not changed since). In
  this render: captions at 0:05.6, 0:47.0, 1:22.3, 1:49.9, 2:04.5, 2:27.2 and 2:47.1, and
  the end card.
- The voice, measured and heard by a speech recogniser, not by a person:
  - `tools/make_voice.py` kept each of the 30 sentences from a take in which Whisper
    (large-v3 turbo) hears the caption's words, before and after processing (spelling
    and homophones aside, such as brake and break). Whisper also hears the narration's
    words in each of the 13 scene files, and in the rendered film's own sound, with the
    effects (and, until 2026-12-12, the bed) under it.
  - Every scene's narration ends at least 0.2 s before its scene does. Nine scenes play
    at the voice's own pace. Four did not fit at it and are sped up by a time-stretch:
    scenes 2 and 8 to 1.04, scene 7 to 1.10 and the end line to 1.03. In scenes 2 and 7
    and the end line each sentence is the shortest take that Whisper hears right. Each
    sentence starts where its picture comes, or 0.35 s after the one before.
  - Each caption comes 0.12 s before its first word, later where the caption before it is
    still being spoken (at most 0.14 s later: scene 10's third caption comes 0.02 s after
    its first word). It stays until 0.6 s after its last word (a scene's last caption
    1 s), unless the next one comes first, or longer where the check's reading floor asks.
  - Each scene file measures −16.03 to −16.35 LUFS, with a true peak of −2.5 dBTP or
    lower.
- Sound, measured but not listened to:
  - `tools/build.py` places every effect from its cue (a scene time, or a run time put
    through the scene's replay clock). In a render without the bed, each of the 28 hits
    sat within 8 ms of where it was placed, one frame after its picture (a 5 ms loudness
    scan of the film's audio). The effects' places in `index.html` have not changed
    since; the scan cannot tell them from the voice now.
  - Effects against the voice, over each effect's first second (the clicks and single
    keys are too short to measure): where they meet, the effects stand 4.1 to 10.2 LU
    under the voice, and the collision's boom (0:47) 3.8 LU under the sentence's last
    words. The dive's whoosh peaks in the pause after scene 1, and the whoosh into
    scene 7 just before its first sentence. These come from a simulation of the mix from
    the same files, gains and volume lanes as `index.html`, which matched the render with
    the bed (−16.1 LUFS integrated in both); the bed was not part of these comparisons.
  - The film measures −16.0 LUFS integrated, 3.0 LU loudness range, −2.1 dBTP true peak,
    with no clipping (with the bed: −16.1 LUFS, 3.3 LU, −1.9 dBTP).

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
- Sound, found by simulating the mix with the first voice (Chatterbox): the SIGKILL glitch
  (1:22) and the end boom were about as loud as the voice (within 0.4 LU), and the error
  tones 1 to 4 LU under it; all were turned down. Where the typing met a word the film
  peaked at −0.6 dBTP; each effect's own peak is now held at −4 dBTP instead of −3.
- Sound, found by simulating the mix with the ElevenLabs voice, whose sentences end later:
  the collision's boom (0:47) stood 3 LU over "truck 2", and the whoosh into scene 3, the
  SIGKILL glitch and the pop at 2:04 only 0.9, 1.9 and 2.9 LU under the words they now
  meet. They were turned down by 7, 4, 3 and 2 dB (the pop's own peak limit had held it
  down already).
- Voice, found by Whisper with the first voice: one take of scene 4 that passed before
  processing said "inside at safe distance" after it. Takes are now checked after
  processing too, and each whole scene file at the end.
- Captions: the reading floor counted the spoken words (`Q N X` as three), which kept
  scene 12's first caption up too long, so the second came 0.25 s after its first word.
  It counts the words on screen now.
- Fit, with the ElevenLabs voice: scene 7's narration did not end 0.2 s before the scene
  did, from the shortest takes either, and ElevenLabs' v4 model ignores its speed
  setting. Its "it does:" is now spoken "it does —" (the caption keeps the colon), and
  `tools/make_voice.py` speeds a scene up in steps of 0.01, at most to `tempo_max` (1.12),
  until it fits: scene 7 ends at 11.77 s at 1.10.
- Sound, found by measuring the first render with effects: each file was placed by its
  loudest sample. The two impacts are low booms that hold their level for two seconds, so
  the end card's boom began two seconds early, still in scene 12. The error tone, two
  beeps, came 0.1 s early, and glitch-1 had faint static before its burst. Each file's
  hit is now where its sound starts (a whoosh's peak for the two whooshes), and glitch-1
  starts at its burst.

## Left as it is

- Lost beacons are not drawn: the arc's dots stop and the arc fades when they are stale.
- Some hard cuts between 3D scenes (0:49, 1:01, 1:19): each changes the camera and the run.
- Silence: with no music, the film is silent wherever neither the voice nor an effect
  plays, 20 s in all: the title card, the pauses between scenes, and 6.3 s at 1:36-1:43,
  where the replay of the process kill runs on after its narration.
- The voice is synthetic (ElevenLabs' `eleven_v4` model and its premade voice River),
  compressed and limited; four scenes are sped up by a time-stretch, 3 to 10 %, which a
  listener may hear. It spells out QNX, CACC, CPUs, slm and AI, and says SIGKILL as "sig
  kill" (the spoken forms are in `src/voice.json`); the captions keep the written forms.

## Open

- A listen: the voice and the mix were measured, and transcribed by Whisper, but not heard
  by a person: whether the voice sounds natural, how it says the spelled-out names, and
  the effects and silences around it.

## Render

`hyperframes render --fps 30 --workers 2`: 177.000 s, 5,310 frames, 1920 x 1080, H.264, AAC
48 kHz stereo, 56 MB; 3.7 minutes on a desktop with a hardware GPU. Scenes, captions,
voice and effects are those of the render before (2026-12-11); only the bed is gone.
