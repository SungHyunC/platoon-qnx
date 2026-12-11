# Review of the HyperFrames platoon film (2026-12-11, the 3D version with a voice)

What was checked before the render, what was fixed, and what was left as it is.

## Checks

- `hyperframes check` (0.10.25): no errors, and none in its audio checks. Warnings left,
  with the reason:
  - `composition_file_too_large` (14 scenes): each scene carries its run's data inline.
    The render loads only GSAP and Three.js, from jsDelivr.
  - `timeline_track_too_dense` (captions): one timed element per caption group, 45 in all.
  - `text_below_floor`: axis ticks, chart labels, terminals and source lines are 16-24 px,
    under the tool's 28 px floor for phone screens. Captions are 40 px.
  - `gsap_repeated_fromto_without_baseline`: entrance and exit of one element, each with
    its own start values; the exits do not render before their time.
  - `console_warning`: Three.js r160 announces the end of its script build; it is pinned.
  - `line_unread`, the end card's line "on screen 2.06 s": frames of the render at 173.2,
    174.0, 174.6, 175.0, 175.8 and 176.8 s all show the whole line, which is in from
    173.1 s, so it stands 3.9 s. The check did not report it before this version; scene 13
    did not change.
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
  this render: captions at 0:05.6, 1:22.7, 2:27.2, 2:46.9, 2:47.1, and the end card.
- The voice, measured and heard by a speech recogniser, not by a person:
  - `tools/make_voice.py` kept each of the 30 sentences from a take in which Whisper
    (large-v3 turbo) hears the caption's words, before and after processing (spelling
    and homophones aside, such as brake and break). Whisper also hears the narration's
    words in each of the 13 scene files, and in the rendered film's own sound, where the
    bed and the effects play too.
  - Every scene's narration ends inside its scene. The voice is slowed to 0.92 of its
    pace, scene 2 to 0.95 (at 0.92 it did not fit its 20 s) and the end line not at all
    (slowed, it did not fit its 5 s). Each sentence starts where its picture comes, or
    0.35 s after the one before.
  - Each caption comes 0.12 s before its first word, later where the caption before it is
    still being spoken (at most 0.14 s later: scene 10's third caption comes 0.02 s after
    its first word). It stays until 0.6 s after its last word (a scene's last caption
    1 s), unless the next one comes first, or longer where the check's reading floor asks.
  - Each scene file measures −16.0 to −16.3 LUFS, with a true peak of −2.5 dBTP or lower.
- Sound, measured but not listened to:
  - `tools/build.py` places every effect from its cue (a scene time, or a run time put
    through the scene's replay clock). In a render without the bed, each of the 28 hits
    sat within 8 ms of where it was placed, one frame after its picture (a 5 ms loudness
    scan of the film's audio). The effects' places in `index.html` are the same in this
    version; the scan cannot tell them from the voice now.
  - The bed's full sections are set 3 LU over its quiet ones, from each section's measured
    loudness. No join stands out of the waveform more than the bar lines inside the
    sections do: the largest sample step near a join is 0.7-3.5 times the local 99.9th
    percentile, against a median of 1.4 and a largest of 7.5 at plain bar lines (measured
    before the voice; the sections and joins have not changed).
  - The bed under the voice is 11.7 to 16.6 LU below it, scene by scene; on its own (the
    title, 1:35-1:43, 2:50-2:52) it plays at −19.5 to −22.6 LUFS.
  - Effects against the voice, over each effect's first second (the clicks and single keys
    are too short to measure): where they meet, the effects stand 5.5 to 10 LU under the
    voice, except the end boom (3.7 LU under) and the "Permission denied" tone (3.1 LU,
    against a stretch that takes in the pause between two sentences). The collision
    (0:47) plays with no voice, at −14.2 LUFS. These come from a simulation of the mix
    from the same files, gains and volume lanes as `index.html`, which matches the
    render: −16.2 LUFS integrated in both.
  - The film measures −16.2 LUFS integrated, 3.8 LU loudness range, −1.5 dBTP true peak,
    with no clipping.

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
- Sound, found by simulating the mix with the voice: the SIGKILL glitch (1:22) and the end
  boom were about as loud as the voice (within 0.4 LU), and the error tones 1 to 4 LU under
  it; all were turned down. Where the typing met a word the film peaked at −0.6 dBTP;
  each effect's own peak is now held at −4 dBTP instead of −3.
- Voice, found by Whisper: one take of scene 4 that passed before processing said "inside
  at safe distance" after it. Takes are now checked after processing too, and each whole
  scene file at the end; that sentence uses another seed.
- Captions: the reading floor counted the spoken words (`Q N X` as three), which kept
  scene 12's first caption up too long, so the second came 0.25 s after its first word.
  It counts the words on screen now.
- Fit: scene 2 did not fit its 20 s at the slowed pace and is spoken at 0.95; the end line
  ran past its 5 s and is spoken at the voice's own pace, from 0.4 s, as its words come in.
- Sound, found by measuring the first render with effects: each file was placed by its
  loudest sample. The two impacts are low booms that hold their level for two seconds, so
  the end card's boom began two seconds early, still in scene 12. The error tone, two
  beeps, came 0.1 s early, and glitch-1 had faint static before its burst. Each file's
  hit is now where its sound starts (a whoosh's peak for the two whooshes), and glitch-1
  starts at its burst.

## Left as it is

- Lost beacons are not drawn: the arc's dots stop and the arc fades when they are stale.
- Some hard cuts between 3D scenes (0:49, 1:01, 1:19): each changes the camera and the run.
- The bed repeats: no track in HeyGen's catalog is as long as the film (nine searches found
  13 to 126 s), so the first 64 s of a 70 s track play two and a half times, cut on bar
  lines. Its full sections come in at the dive (0:17), at scene 4's cut (0:49), 1.3 s
  before the process kill (1:21), at 1:53 and after the results land (2:25); the quiet
  ones carry the title, the blackout (from 1:05), the terminal and the end.
- The voice is synthetic (Chatterbox's built-in voice), slowed by a time-stretch to 0.92
  of its pace and compressed, which a listener may hear. It spells out QNX, CACC, slm and
  AI, and says SIGKILL as "sig kill" (the spoken forms are in `src/voice.json`); the
  captions keep the written forms.

## Open

- A listen: the voice and the mix were measured, and transcribed by Whisper, but not heard
  by a person: whether the voice sounds natural, how it says the spelled-out names, and
  the bed and the effects under it.

## Render

`hyperframes render --fps 30 --workers 2`: 177.000 s, 5,310 frames, 1920 x 1080, H.264, AAC
48 kHz stereo, about 60 MB; 3.5 minutes on a desktop with a hardware GPU. The scenes are
those of the previous render; the captions' times changed, to follow the voice.
