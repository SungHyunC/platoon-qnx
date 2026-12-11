"""Build the HyperFrames compositions from src/ and data/.

    python tools/build.py

src/scenes/<id>.html are scene files with placeholders that this script fills:

    /*@CSS*/            src/lib/common.css
    /*@LIB*/            src/lib/road.js and src/lib/scene.js
    /*@DATA:name*/      data/<name>.json, inline (a composition may not fetch files)
    <!--@TERM:name-->   material/<name>.txt, one div per line, exactly as the guest
                        printed it
    <!--@ROWS:name-->   the same folder's <name>.txt as rows of two cells

It writes compositions/<id>.html, compositions/captions.html (from src/captions.json)
and index.html (the scene hosts, the captions host and the sound of src/sound.json: the
narration in assets/voice/, placed by data/voice.json from tools/make_voice.py, a music
bed in assets/bgm/ if src/sound.json has one (the film has none), lowered while the voice
speaks, and the effects in assets/sfx/, from tools/get_sound.sh). The scene table below
is the script's (docs/video/script.md): 14 scenes, 177 s.
"""

from __future__ import annotations

import html
import json
import re
import sys
from itertools import pairwise
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
MATERIAL = HERE / "material"

# id, start (s), length (s): the script's scene times
SCENES = [
    ("s00", 0, 5), ("s01", 5, 12), ("s02", 17, 20), ("s03", 37, 12), ("s04", 49, 12),
    ("s05", 61, 18), ("s06", 79, 24), ("s07", 103, 12), ("s08", 115, 15), ("s09", 130, 11),
    ("s10", 141, 13), ("s11", 154, 10), ("s12", 164, 8), ("s13", 172, 5),
]
TOTAL = 177
FPS = 30
BED_LANES = (3, 7)  # the bed's sections, alternating where two crossfade
SFX_LANES = (4, 5, 6)  # the effects: one lane, a second only where two overlap
VOICE_LANE = 8  # the narration
# The voice files are mono and play in both channels, which BS.1770 hears this much louder
MONO_IN_STEREO_DB = 3.01
SFX_PEAK_DBTP = -4.0  # an effect on its own peaks at most here
MAX_VOLUME = 3.98  # data-volume's ceiling (+12 dB)


def data_json(name: str) -> str:
    text = (HERE / "data" / f"{name}.json").read_text(encoding="utf-8")
    json.loads(text)  # must parse
    return text.replace("</", "<\\/")


def term_lines(name: str) -> str:
    lines = (MATERIAL / f"{name}.txt").read_text(encoding="utf-8").rstrip("\n").split("\n")
    out = []
    for k, ln in enumerate(lines):
        cls = "tl cmd" if ln.startswith(("$ ", "# ")) else "tl"
        out.append(f'<div class="{cls}" data-k="{k}">{html.escape(ln) or "&#8203;"}</div>')
    return "\n      ".join(out)


def table_rows(name: str) -> str:
    """A material table (columns split by two or more spaces) as rows of two cells."""
    lines = (MATERIAL / f"{name}.txt").read_text(encoding="utf-8").rstrip("\n").split("\n")
    out = []
    for k, ln in enumerate(lines):
        cells = re.split(r"\s{2,}", ln.strip(), maxsplit=1)
        if len(cells) != 2:
            raise SystemExit(f"{name}.txt line {k + 1}: not two columns: {ln!r}")
        cls = "row th" if k == 0 else "row"
        out.append(f'<div class="{cls}"><span class="f">{html.escape(cells[0])}</span>'
                   f'<span class="w">{html.escape(cells[1])}</span></div>')
    return "\n      ".join(out)


def build_scene(sid: str, lib: str, css: str) -> str:
    src = (HERE / "src" / "scenes" / f"{sid}.html").read_text(encoding="utf-8")
    src = src.replace("/*@CSS*/", css).replace("/*@LIB*/", lib)
    src = re.sub(r"/\*@DATA:(\w+)\*/", lambda m: data_json(m.group(1)), src)
    src = re.sub(r"<!--@TERM:(\w+)-->", lambda m: term_lines(m.group(1)), src)
    src = re.sub(r"<!--@ROWS:(\w+)-->", lambda m: table_rows(m.group(1)), src)
    left = re.findall(r"/\*@\w+[^*]*\*/|<!--@\w+", src)
    if left:
        raise SystemExit(f"{sid}: unfilled placeholders {left}")
    if f'data-composition-id="{sid}"' not in src or f'window.__timelines["{sid}"]' not in src:
        raise SystemExit(f"{sid}: root id or timeline key does not match the scene id")
    return src


def build_captions() -> str:
    caps = json.loads((HERE / "src" / "captions.json").read_text(encoding="utf-8"))
    start = {sid: s for sid, s, _ in SCENES}
    length = {sid: d for sid, _, d in SCENES}
    groups, prev_end = [], 0.0
    for scene in caps["scenes"]:
        sid = scene["scene"]
        for a, b, text in scene["groups"]:
            if not (0 <= a < b <= length[sid]):
                raise SystemExit(f"caption outside scene {sid}: {a}-{b} {text!r}")
            t0, t1 = round(start[sid] + a, 3), round(start[sid] + b, 3)
            if t0 < prev_end - 1e-9:
                raise SystemExit(f"captions overlap at {t0}: {text!r}")
            prev_end = t1
            groups.append((t0, t1, text))
    divs = []
    for n, (t0, t1, text) in enumerate(groups):
        divs.append(
            f'<div id="cap-{n:02d}" class="clip cap" data-start="{t0:g}" '
            f'data-duration="{round(t1 - t0, 3):g}" data-track-index="0">'
            f'<span class="cap-t">{html.escape(text)}</span></div>')
    body = "\n    ".join(divs)
    # the template's lines are the generated file's, so a long one stays long (noqa below)
    return f"""<template>
  <style>
    #root {{ position: absolute; inset: 0; pointer-events: none; }}
    .cap {{ position: absolute; left: 0; top: 906px; width: 1920px; height: 120px;
            display: flex; align-items: center; justify-content: center; }}
    .cap-t {{ display: block; max-width: 1560px; text-align: center; color: #191919;
              background: #ffffff; border-radius: 14px; padding: 12px 30px;
              font-family: Roboto, sans-serif; font-weight: 500; font-size: 40px;
              line-height: 1.25; }}
  </style>
  <div id="root" data-composition-id="captions" data-width="1920" data-height="1080">
    {body}
  </div>
  <script>
    (function () {{
      var tl = gsap.timeline({{ paused: true }});
      document.querySelectorAll(".cap").forEach(function (g) {{
        if (!/^cap-\\d+$/.test(g.id)) return;
        var a = parseFloat(g.getAttribute("data-start")), d = parseFloat(g.getAttribute("data-duration"));
        var s = g.querySelector(".cap-t");
        tl.fromTo(s, {{ opacity: 0 }}, {{ opacity: 1, duration: 0.12, ease: "power2.out" }}, a);
        tl.fromTo(s, {{ opacity: 1 }}, {{ opacity: 0, duration: 0.12, ease: "power2.in",
                                       immediateRender: false }}, a + d - 0.12);
      }});
      tl.set({{}}, {{}}, {TOTAL});
      window.__timelines["captions"] = tl;
    }})();
  </script>
</template>
"""  # noqa: E501


def check_narration() -> None:
    """The captions must be the script's narration, word for word, scene by scene."""
    script = HERE.parent / "docs" / "video" / "script.md"
    if not script.exists():
        print("script.md not found: narration not checked")
        return
    said: dict[str, str] = {}
    cur = None
    for ln in script.read_text(encoding="utf-8").splitlines():
        m = re.match(r"## (\d+) · ", ln)
        if m:
            cur = f"s{int(m.group(1)):02d}"
            continue
        if cur and ln.startswith(">"):
            said[cur] = (said.get(cur, "") + " " + ln[1:].strip()).strip()
    caps = json.loads((HERE / "src" / "captions.json").read_text(encoding="utf-8"))
    shown = {s["scene"]: " ".join(g[2] for g in s["groups"]) for s in caps["scenes"]}
    for sid, text in said.items():
        if sid not in shown:
            print(f"{sid}: narration not in captions (must be on screen): {text!r}")
        elif " ".join(shown[sid].split()) != " ".join(text.split()):
            raise SystemExit(f"{sid}: captions differ from the script\n  script:   {text}\n"
                             f"  captions: {shown[sid]}")
    for sid in shown:
        if sid not in said:
            raise SystemExit(f"{sid}: captions but no narration in the script")


def replay_u(sid: str, t: float) -> float:
    """Scene time at which a replay scene shows scenario time t: road.js clock(t0, slow).u(t)."""
    src = (HERE / "src" / "scenes" / f"{sid}.html").read_text(encoding="utf-8")
    m = re.search(r"/\*@DATA:(\w+)\*/", src)
    if not m:
        raise SystemExit(f"sound.json: {sid} replays no run, so a cue there needs 'at'")
    d = json.loads((HERE / "data" / f"{m.group(1)}.json").read_text(encoding="utf-8"))
    segs, at, u = [], d["t0"], 0.0
    for a, b, speed in d.get("slow") or []:
        if a > at:
            segs.append((u, at, a, 1.0))
            u, at = u + a - at, a
        segs.append((u, a, b, speed))
        u, at = u + (b - a) / speed, b
    segs.append((u, at, float("inf"), 1.0))
    for u0, g0, g1, speed in segs:
        if t <= g1:
            return u0 + max(0.0, t - g0) / speed
    return 0.0


def voice_clips(mix: dict) -> tuple[list[str], list[tuple[float, float]]]:
    """The narration of data/voice.json (tools/make_voice.py): one clip per scene, at
    mix.level, and the film seconds in which each sentence is spoken."""
    path = HERE / "data" / "voice.json"
    if not path.exists():
        print("sound: no voice (data/voice.json), music and effects only")
        return [], []
    start = {sid: s for sid, s, _ in SCENES}
    clips, spoken = [], []
    for sid, e in json.loads(path.read_text(encoding="utf-8"))["scenes"].items():
        if not (HERE / e["file"]).exists():
            raise SystemExit(f"voice: {e['file']} is missing (tools/make_voice.py)")
        db = mix["level"] - e["lufs"] - MONO_IN_STEREO_DB
        vol = min(MAX_VOLUME, round(10 ** (db / 20), 3))
        clips.append(
            f'<audio id="vo-{sid}" class="clip" src="{e["file"]}"'
            f' data-start="{start[sid] + e["start"]:.3f}" data-duration="{e["length"]:.3f}"\n'
            f'             data-volume="{vol}" data-track-index="{VOICE_LANE}"></audio>')
        spoken += [(start[sid] + a, start[sid] + b) for a, b, *_ in e["sentences"]]
    print(f"sound: voice in {len(clips)} scenes, {sum(b - a for a, b in spoken):.1f} s")
    return clips, sorted(spoken)


def duck(mix: dict, spoken: list[tuple[float, float]]) -> list[tuple[float, float]]:
    """The bed's gain over the film as (second, gain) corners: mix.duck dB down from
    mix.down seconds before the voice to mix.up seconds after it, and down across any pause
    shorter than mix.gap seconds."""
    runs: list[list[float]] = []
    for a, b in spoken:
        if runs and a - runs[-1][1] < mix["gap"]:
            runs[-1][1] = max(runs[-1][1], b)
        else:
            runs.append([a, b])
    low, pts = 10 ** (mix["duck"] / 20), [(0.0, 1.0)]
    for a, b in runs:
        pts += [(a - mix["down"], 1.0), (a, low), (b, low), (b + mix["up"], 1.0)]
    if runs:
        up = ", ".join(f"{b:.1f}-{a:.1f}" for (_, b), (a, _) in pairwise(runs))
        print(f"sound: bed down under the voice from {runs[0][0]:.1f} s; up again in {up}")
    return pts


def gain_at(pts: list[tuple[float, float]], t: float) -> float:
    for (t0, g0), (t1, g1) in pairwise(pts):
        if t0 <= t <= t1:
            return g0 if t1 == t0 else g0 + (g1 - g0) * (t - t0) / (t1 - t0)
    return pts[-1][1] if t > pts[-1][0] else pts[0][1]


def automation(pts: list[tuple[float, float]], c0: float, c1: float) -> str:
    """A data-automation volume lane for a clip from film second c0 to c1: pts, clip-relative."""
    inner = [(t - c0, g) for t, g in pts if c0 < t < c1]
    lane = [(0.0, gain_at(pts, c0)), *inner, (c1 - c0, gain_at(pts, c1))]
    spec = {"version": 1, "lanes": [{"target": "volume", "points": [
        {"t": round(t, 3), "v": round(g, 4)} for t, g in lane]}]}
    return html.escape(json.dumps(spec, separators=(",", ":")))


def bed_clips(bed: dict, src: str, gain: list[tuple[float, float]]) -> list[str]:
    """The music bed: its sections in the order bed.play gives, each at its own level, under
    the gain corners of duck() (a volume lane on every clip).

    Sections are cut on bar lines. Two clips meet in a crossfade of bed.xfade seconds. It
    ends on the bar line when the track has that much before the incoming section (between
    neighbouring sections that is the same audio on both sides, so only the level moves);
    at the jump back to the track's start it runs on past the bar line.
    """
    xf, secs, order = bed["xfade"], bed["sections"], bed["play"]
    pre = [0.0] + [min(xf, secs[k]["from"]) for k in order[1:]]  # lead-in before the bar line
    clips, t = [], bed["start"]
    for n, k in enumerate(order):
        s = secs[k]
        last = n == len(order) - 1
        post = 0.0 if last else xf - pre[n + 1]  # tail past the bar line, under the next fade-in
        length = s["to"] - s["from"]
        if t + length + post > TOTAL:
            raise SystemExit(f"sound.json: the bed's section {n} ends after the film")
        db = bed["level"] + s["over"] - s["lufs"]
        vol = min(MAX_VOLUME, round(10 ** (db / 20), 3))
        fade_in = bed["fade_in"] if n == 0 else xf
        fade_out = bed["fade_out"] if last else xf
        c0, c1 = t - pre[n], t + length + post
        clips.append(
            f'<audio id="bgm-{n:02d}" class="clip" src="{src}"'
            f' data-start="{c0:.3f}" data-duration="{c1 - c0:.3f}"\n'
            f'             data-media-start="{s["from"] - pre[n]:.3f}" data-volume="{vol}"'
            f' data-fade-in="{fade_in:g}" data-fade-out="{fade_out:g}"'
            f' data-track-index="{BED_LANES[n % 2]}"\n'
            f'             data-automation="{automation(gain, c0, c1)}"></audio>')
        t += length
    print(f"sound: music bed, {len(order)} sections, {bed['start']:g}-{t:.3f} s")
    return clips


def build_sound() -> list[str]:
    """The <audio> clips of src/sound.json: the narration, a music bed under it if the file
    has one, and the effects, each on its action."""
    spec = json.loads((HERE / "src" / "sound.json").read_text(encoding="utf-8"))
    bed, files = spec.get("bed"), spec["files"]
    start = {sid: s for sid, s, _ in SCENES}
    clips, spoken = voice_clips(spec["voice"])
    bgm = HERE / "assets" / "bgm"
    beds = sorted(bgm.glob("bed.*")) if bgm.is_dir() else []
    if not bed:
        print("sound: no music bed (none in src/sound.json)")
    elif beds:
        clips += bed_clips(bed, beds[0].relative_to(HERE).as_posix(),
                           duck(spec["voice"], spoken))
    else:
        print("sound: no music bed (assets/bgm/bed.*)")
    cues = []
    for c in spec["cues"]:
        f = files[c["sfx"]]
        at = c["at"] if "at" in c else replay_u(c["scene"], c["replay"])
        cut = f.get("from", 0.0)  # a quiet lead-in before the sound, left out
        # the hit one frame after the picture
        t0 = start[c["scene"]] + at + 1 / FPS - f["hit"] + cut
        length = (f["hit"] + c["len"] + 0.1 if "len" in c else f["len"]) - cut
        if t0 < 0 or t0 + length > TOTAL:
            raise SystemExit(f"sound.json: {c['sfx']} at {t0:.2f} s does not fit in the film")
        db = min(spec["sfx_level"] + c["over"] - f["lufs"], SFX_PEAK_DBTP - f["tp"])
        cues.append((t0, length, cut, c, min(MAX_VOLUME, round(10 ** (db / 20), 3))))
    busy: dict[int, float] = {}
    missing = set()
    for n, (t0, length, cut, c, vol) in enumerate(sorted(cues, key=lambda q: q[0])):
        src = HERE / "assets" / "sfx" / f"{c['sfx']}.mp3"
        if not src.exists():
            missing.add(c["sfx"])
            continue
        lane = next((k for k in SFX_LANES if busy.get(k, -1.0) <= t0), None)
        if lane is None:
            raise SystemExit(
                f"sound.json: more than {len(SFX_LANES)} effects overlap at {t0:.2f} s")
        busy[lane] = t0 + length
        fade = ' data-fade-out="0.08"' if "len" in c else ""
        if cut:
            fade = f' data-media-start="{cut:g}" data-fade-in="0.02"' + fade
        clips.append(
            f'<audio id="sfx-{n:02d}" class="clip" src="assets/sfx/{c["sfx"]}.mp3"'
            f' data-start="{t0:.3f}" data-duration="{length:.3f}"\n'
            f'             data-volume="{vol}"{fade} data-track-index="{lane}"></audio>')
    if missing:
        print("sound: effects not fetched, left out:", ", ".join(sorted(missing)),
              "(run tools/get_sound.sh)")
    print(f"sound: {sum(1 for c in clips if 'sfx-' in c)} effects")
    return clips


def build_index() -> str:
    hosts = []
    for sid, s, d in SCENES:
        if not (HERE / "compositions" / f"{sid}.html").exists():
            print(f"index: {sid} not built yet, left out")
            continue
        hosts.append(
            f'<div id="{sid}" data-composition-id="{sid}"'
            f' data-composition-src="compositions/{sid}.html"\n'
            f'           data-start="{s}" data-duration="{d}" data-track-index="1"'
            f' data-track-kind="graphics"\n'
            f'           data-width="1920" data-height="1080"></div>')
    hosts.append(
        '<div id="captions" data-composition-id="captions"'
        ' data-composition-src="compositions/captions.html"\n'
        f'           data-start="0" data-duration="{TOTAL}" data-track-index="2"'
        ' data-track-kind="captions"\n'
        '           data-width="1920" data-height="1080"></div>')
    hosts += build_sound()
    body = "\n      ".join(hosts)
    # as in build_captions: the template's lines are the generated file's (noqa below)
    return f"""<!doctype html>
<html lang="en">
  <head>
    <meta charset="UTF-8" />
    <meta name="viewport" content="width=1920, height=1080" />
    <title>Platoon: a deterministic safety supervisor on QNX 8.0</title>
    <script src="https://cdn.jsdelivr.net/npm/gsap@3.15.0/dist/gsap.min.js"></script>
    <script src="https://cdn.jsdelivr.net/npm/three@0.160.0/build/three.min.js"></script>
    <style>
      * {{ margin: 0; padding: 0; box-sizing: border-box; }}
      html, body {{ margin: 0; width: 1920px; height: 1080px; overflow: hidden; background: #e9e4da; }}
      #root {{ position: relative; width: 100%; height: 100%; background: #e9e4da; }}
    </style>
  </head>
  <body>
    <!-- generated by tools/build.py from src/: edit there, then rebuild -->
    <div id="root" data-composition-id="main" data-start="0" data-duration="{TOTAL}"
         data-width="1920" data-height="1080">
      {body}
    </div>
    <script>
      window.__timelines = window.__timelines || {{}};
      window.__timelines["main"] = gsap.timeline({{ paused: true }});
    </script>
  </body>
</html>
"""  # noqa: E501


def main() -> int:
    assert sum(d for _, _, d in SCENES) == TOTAL
    for (_, s, d), (_, s2, _) in pairwise(SCENES):
        assert s + d == s2, "scenes must be back to back"
    lib = "\n".join((HERE / "src" / "lib" / f).read_text(encoding="utf-8")
                    for f in ("road.js", "scene.js", "drive3d.js"))
    css = (HERE / "src" / "lib" / "common.css").read_text(encoding="utf-8")
    out = HERE / "compositions"
    out.mkdir(exist_ok=True)
    only = set(sys.argv[1:])
    for sid, _, _ in SCENES:
        if only and sid not in only:
            continue
        if not (HERE / "src" / "scenes" / f"{sid}.html").exists():
            print(f"{sid}: no source yet")
            continue
        text = build_scene(sid, lib, css)
        (out / f"{sid}.html").write_text(text, encoding="utf-8", newline="\n")
        print(f"{sid}.html {len(text) / 1024:7.1f} KiB")
    check_narration()
    (out / "captions.html").write_text(build_captions(), encoding="utf-8", newline="\n")
    (HERE / "index.html").write_text(build_index(), encoding="utf-8", newline="\n")
    print("captions.html, index.html")
    return 0


if __name__ == "__main__":
    sys.exit(main())
