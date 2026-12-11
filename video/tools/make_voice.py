"""Make the film's narration: src/voice.json's sentences spoken by a text-to-speech engine,
placed in their scenes, and the captions timed to the words.

    ELEVENLABS_API_KEY=... <python> tools/make_voice.py [scene ...]

The engine is the voice's 'engine': "elevenlabs" (the ElevenLabs API: the voice 'voice_id', the
model 'model', its 'settings'; each sentence is sent with the sentences before and after it in
its scene, so it is spoken as part of them; the key comes from $ELEVENLABS_API_KEY) or
"chatterbox" (Resemble AI's Chatterbox, run locally: chatterbox-tts 0.1.7 and PyTorch with
CUDA). Either way it needs a Python with PyTorch (CUDA), torchaudio and transformers, and ffmpeg
with the rubberband filter on the PATH; Whisper and the aligner come from Hugging Face and
PyTorch's site on first use. For each sentence it makes takes with seeds 'seed', 'seed' + 1, ...
and keeps the first in which Whisper (large-v3 turbo) hears the caption words, or the closest
after 'tries' takes. It slows the take by 'tempo' (1: the voice's own pace) and compresses it
(shape), finds every word with torchaudio's MMS_FA aligner, trims the take to its words, sets it
to 'lufs' and limits it to 'peak'. When a scene's sentences do not fit at 'tempo', it tries a
little faster, up to 'tempo_max' (default 1). Takes are cached in .media/voice/, so a second run
only places them again. It writes:

    assets/voice/<scene>.wav   the scene's narration, 24 kHz mono, from its first word
    data/voice.json            where each file starts in its scene, its loudness and peak,
                               and the times of its sentences and caption groups
    src/captions.json          the caption groups' times, from the words (the text stays)
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / "tools"))
os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")

from build import SCENES  # noqa: E402

SR = 24000  # Chatterbox's rate and ElevenLabs' pcm_24000, kept in the files
ASR_SR = 16000  # Whisper's and the aligner's
PAD = (0.04, 0.14)  # sound kept before a take's first word and after its last
LEAD = 0.12  # a caption shows this long before its first word
HOLD = 0.6  # and stays this long after its last word, unless the next one comes
GAP = 0.04  # between two captions
TAIL = 1.0  # a scene's last caption stays this long after its words
END_MARGIN = 0.2  # a scene's narration ends at least this long before the scene does
# what Whisper writes for a few of the spoken forms, and the caption's own words; and
# homophones, which no ear can tell apart
SAME = [("sig kill", "sigkill"), ("read me", "readme"), ("ms", "millisecond"),
        ("milliseconds", "millisecond"), ("seconds", "second"), ("re ran", "reran"),
        ("break", "brake"), ("breaks", "brakes"), ("breaking", "braking"), ("right", "write")]


def read_floor(n_words: int) -> float:
    """The shortest time `hyperframes check` lets a caption of n words stay on screen."""
    return 0.75 * (0.5 + 0.3 * n_words) + 0.05


def spoken_words(text: str) -> list[str]:
    """The words of a spoken form as the aligner reads them: a to z and the apostrophe."""
    return re.sub(r"[^a-z' ]", " ", text.lower().replace("-", " ")).split()


class Voice:
    def __init__(self, v: dict) -> None:
        import torch
        import torchaudio
        from transformers import pipeline
        from transformers.models.whisper.english_normalizer import EnglishTextNormalizer

        self.v, self.torch, self.ta = v, torch, torchaudio
        self.engine = v.get("engine", "chatterbox")
        if self.engine == "chatterbox":
            from chatterbox.tts import ChatterboxTTS
            self.tts = ChatterboxTTS.from_pretrained(device="cuda")
        elif self.engine == "elevenlabs":
            self.key = os.environ.get("ELEVENLABS_API_KEY", "")
            if not self.key:
                raise SystemExit("voice: set ELEVENLABS_API_KEY for the ElevenLabs engine")
        else:
            raise SystemExit(f"voice: unknown engine {self.engine!r}")
        self.asr = pipeline("automatic-speech-recognition", model="openai/whisper-large-v3-turbo",
                            dtype=torch.float16, device="cuda:0")
        self.norm = EnglishTextNormalizer(self.asr.tokenizer.english_spelling_normalizer)
        fa = torchaudio.pipelines.MMS_FA
        self.fa, self.fa_tok, self.fa_align = (fa.get_model(with_star=False).to("cuda"),
                                               fa.get_tokenizer(), fa.get_aligner())
        self.cache = HERE / ".media" / "voice"
        self.cache.mkdir(parents=True, exist_ok=True)

    def words(self, text: str) -> list[str]:
        s = self.norm(re.sub(r"([a-z])([A-Z0-9])", r"\1 \2", text))  # "TruckOne's", "truck2's"
        s = re.sub(r"\b([a-z]) (?=[a-z]\b)", r"\1", s)  # spelled letters: "q n x" is "qnx"
        for a, b in SAME:
            s = re.sub(rf"\b{a}\b", b, s)
        return s.split()

    def make(self, text: str, seed: int, before: str = "", after: str = "",
             settings: dict | None = None) -> np.ndarray:
        """A take of text: made once, then read from the cache. before and after are the
        sentences around it in its scene, settings its voice settings (ElevenLabs only)."""
        v = self.v
        settings = settings or v.get("settings", {})
        if self.engine == "chatterbox":
            key = json.dumps([v["model"], text, seed, v["exaggeration"], v["cfg_weight"],
                              v["temperature"]])
        else:
            key = json.dumps([self.engine, v["model"], v["voice_id"], settings, text, seed,
                              before, after], sort_keys=True)
        path = self.cache / f"{hashlib.sha1(key.encode()).hexdigest()[:16]}.wav"
        if not path.exists():
            if self.engine == "chatterbox":
                self.torch.manual_seed(seed)
                wav = self.tts.generate(text, exaggeration=v["exaggeration"],
                                        cfg_weight=v["cfg_weight"],
                                        temperature=v["temperature"])
                self.ta.save(str(path), wav.cpu(), SR)
            else:
                import soundfile as sf
                sf.write(path, self.eleven(text, seed, before, after, settings), SR,
                         subtype="PCM_16")
        wav, sr = self.ta.load(str(path))
        assert sr == SR
        return wav[0].numpy()

    def eleven(self, text: str, seed: int, before: str, after: str,
               settings: dict) -> np.ndarray:
        """text spoken by ElevenLabs' text-to-speech API, as 16-bit PCM at SR."""
        import urllib.error
        import urllib.request
        v = self.v
        body = {"text": text, "model_id": v["model"], "seed": seed, "voice_settings": settings}
        if before:
            body["previous_text"] = before
        if after:
            body["next_text"] = after
        req = urllib.request.Request(
            f"https://api.elevenlabs.io/v1/text-to-speech/{v['voice_id']}?output_format=pcm_{SR}",
            data=json.dumps(body).encode(), method="POST",
            headers={"xi-api-key": self.key, "Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=180) as r:
                pcm = r.read()
        except urllib.error.HTTPError as e:
            raise SystemExit(f"ElevenLabs: HTTP {e.code}: {e.read()[:300]!r}") from None
        return np.frombuffer(pcm, dtype="<i2").astype(np.float32) / 32768

    def heard(self, audio: np.ndarray) -> str:
        import librosa
        r = self.asr({"raw": librosa.resample(audio, orig_sr=SR, target_sr=ASR_SR),
                      "sampling_rate": ASR_SR}, generate_kwargs={"language": "en"})
        return r["text"].strip()

    def take(self, text: str, ref: str, s: dict, tempo: float, before: str = "",
             after: str = "") -> tuple[np.ndarray, int, str, int]:
        """The first take of sentence s that Whisper hears as ref, as made and once shaped at
        tempo (with s's 'shortest': the shortest of all such takes), else the one with the
        fewest wrong words. Seeds count from s's own 'seed', if it has one; s's own 'settings'
        replace those of the voice (ElevenLabs)."""
        want, best, shortest = self.words(ref), None, s.get("shortest", False)
        settings = {**self.v.get("settings", {}), **s.get("settings", {})}
        for k in range(self.v["tries"]):
            seed = s.get("seed", self.v["seed"]) + k
            audio = self.make(text, seed, before, after, settings)
            said = self.heard(audio)
            wrong = edit_distance(want, self.words(said))
            if wrong == 0:
                said = self.heard(shape(audio, tempo))
                wrong = edit_distance(want, self.words(said))
            if best is None or (wrong, len(audio) if shortest else 0) < (
                    best[3], len(best[0]) if shortest else 0):
                best = (audio, seed, said, wrong)
            if wrong == 0 and not shortest:
                break
        return best

    def align(self, audio: np.ndarray, words: list[str]) -> list[tuple[float, float]]:
        """Start and end (s) of every word in audio."""
        import librosa
        x = self.torch.from_numpy(librosa.resample(audio, orig_sr=SR, target_sr=ASR_SR))
        with self.torch.inference_mode():
            emission, _ = self.fa(x[None].to("cuda"))
            spans = self.fa_align(emission[0], self.fa_tok(words))
        ratio = x.shape[0] / emission.shape[1] / ASR_SR
        return [(s[0].start * ratio, s[-1].end * ratio) for s in spans]


def edit_distance(a: list[str], b: list[str]) -> int:
    d = list(range(len(b) + 1))
    for i, x in enumerate(a, 1):
        prev, d[0] = d[0], i
        for j, y in enumerate(b, 1):
            prev, d[j] = d[j], min(d[j] + 1, d[j - 1] + 1, prev + (x != y))
    return d[len(b)]


def shape(audio: np.ndarray, tempo: float) -> np.ndarray:
    """A take as voice-over usually is, through ffmpeg: slowed (tempo < 1) by rubberband with
    pitch and formants kept, high-passed at 70 Hz, its phase rotated (four all-pass stages at
    180 Hz make a voice's peaks more even) and compressed 3:1 above -24 dBFS RMS, so that the
    limiter after it only catches the odd peak. The take comes in at -20 LUFS."""
    import soundfile as sf
    chain = ([f"rubberband=tempo={tempo}:transients=smooth:detector=soft:formant=preserved"
              ":pitchq=quality"] if tempo != 1.0 else [])
    chain += ["highpass=f=70"] + ["allpass=f=180:width_type=q:w=0.7"] * 4
    chain += ["acompressor=threshold=-24dB:ratio=3:attack=3:release=100:knee=6:detection=rms"]
    audio = audio * 10 ** ((-20.0 - loudness(audio)) / 20)
    with tempfile.TemporaryDirectory() as tmp:
        src, dst = Path(tmp) / "in.wav", Path(tmp) / "out.wav"
        sf.write(src, audio, SR, subtype="FLOAT")
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(src), "-af", ",".join(chain),
                        "-c:a", "pcm_f32le", str(dst)], check=True)
        out, sr = sf.read(dst, dtype="float32")
    assert sr == SR
    return out


def limit(audio: np.ndarray, ceiling_db: float) -> np.ndarray:
    """Peaks over ceiling_db (dBTP) brought down to it: 3 ms look-ahead, 60 ms release. The
    peaks are read 4 times oversampled, as true peak is: at 24 kHz the hiss of an s sits close
    to the top of the band and peaks between samples."""
    from scipy.ndimage import minimum_filter1d, uniform_filter1d
    from scipy.signal import resample_poly
    look = int(0.003 * SR)
    peak = np.abs(resample_poly(audio, 4, 1)).reshape(-1, 4).max(axis=1)
    want = np.minimum(1.0, 10 ** (ceiling_db / 20) / np.maximum(peak, 1e-9))
    hold = minimum_filter1d(want, size=2 * look + 1)  # down before the peak arrives
    rel, cur, gain = np.exp(-1.0 / (0.06 * SR)), 1.0, np.empty_like(hold)
    for i, w in enumerate(hold):
        cur = w if w < cur else w + (cur - w) * rel
        gain[i] = cur
    return audio * uniform_filter1d(gain, size=look)


def loudness(audio: np.ndarray) -> float:
    import pyloudnorm
    return float(pyloudnorm.Meter(SR).integrated_loudness(audio))


def true_peak(audio: np.ndarray) -> float:
    from scipy.signal import resample_poly
    return float(20 * np.log10(np.max(np.abs(resample_poly(audio, 4, 1))) + 1e-12))


def caption_times(spans: list[tuple[float, float, int]], length: float) -> list[list[float]]:
    """Each caption group's on and off time from its words' (start, end) and the number of
    words the caption shows (what the reading floor counts; 'Q N X' is spoken as three)."""
    out: list[list[float]] = []
    for i, (w0, w1, n) in enumerate(spans):
        a = max(w0 - LEAD, out[-1][1] + GAP if out else 0.0)
        if i + 1 < len(spans):
            b = max(min(w1 + HOLD, spans[i + 1][0] - LEAD - GAP), w1)
        else:
            b = min(w1 + TAIL, length - 0.15)
        b = max(b, a + read_floor(n))
        if a - (w0 - LEAD) > 0.25:
            print(f"    caption {i} shows {a - w0:+.2f} s after its first word")
        if b > length - 0.05:
            raise SystemExit(f"caption {i} would stay past the scene's end")
        out.append([round(a, 2), round(b, 2)])
    return out


def place(voice: Voice, v: dict, takes: list, tempo: float) -> tuple[list, list, float]:
    """A scene's takes slowed to tempo, trimmed to their words and placed: each sentence at
    its 'at', or 'pause' after the one before. Returns (start, audio, seed, tempo) per sentence,
    (start, end, word count) per caption group, and where the last sentence ends."""
    placed, spans, t_end = [], [], None
    for s, audio, seed in takes:
        audio = shape(audio, s.get("tempo", tempo))
        per = [spoken_words(g) for g in s["say"]]
        w = voice.align(audio, [x for p in per for x in p])
        a0, a1 = max(0.0, w[0][0] - PAD[0]), min(len(audio) / SR, w[-1][1] + PAD[1])
        audio = audio[int(a0 * SR):int(a1 * SR)].copy()
        ramp = int(0.02 * SR)
        audio[:ramp // 4] *= np.linspace(0, 1, ramp // 4)
        audio[-ramp:] *= np.linspace(1, 0, ramp)
        audio = limit(audio * 10 ** ((v["lufs"] - loudness(audio)) / 20), v["peak"])
        t0 = s["at"] if t_end is None else max(s["at"], t_end + v["pause"])
        j = 0
        for p in per:
            spans.append((t0 + w[j][0] - a0, t0 + w[j + len(p) - 1][1] - a0, len(p)))
            j += len(p)
        placed.append((t0, audio, seed, s.get("tempo", tempo)))
        t_end = t0 + len(audio) / SR
    return placed, spans, t_end


def main(argv: list[str]) -> int:
    import soundfile as sf

    spec = json.loads((HERE / "src" / "voice.json").read_text(encoding="utf-8"))
    cap_path = HERE / "src" / "captions.json"
    caps = json.loads(cap_path.read_text(encoding="utf-8"))
    v, only = spec["voice"], set(argv)
    length = {sid: d for sid, _, d in SCENES}
    groups = {s["scene"]: s["groups"] for s in caps["scenes"]}
    data_path = HERE / "data" / "voice.json"
    data = (json.loads(data_path.read_text(encoding="utf-8")) if data_path.exists()
            else {"scenes": {}})
    out_dir = HERE / "assets" / "voice"
    out_dir.mkdir(parents=True, exist_ok=True)
    voice = Voice(v)
    for scene in spec["scenes"]:
        sid = scene["scene"]
        if only and sid not in only:
            continue
        refs = [g[2] for g in groups.get(sid, [])]
        n_say = sum(len(s["say"]) for s in scene["sentences"])
        if refs and len(refs) != n_say:
            raise SystemExit(f"{sid}: {n_say} spoken groups for {len(refs)} caption groups")
        takes, k = [], 0
        texts = [" ".join(s["say"]) for s in scene["sentences"]]
        for i, s in enumerate(scene["sentences"]):
            text = texts[i]
            ref = " ".join(refs[k:k + len(s["say"])]) if refs else scene["text"]
            audio, seed, said, wrong = voice.take(text, ref, s, s.get("tempo", v["tempo"]),
                                                  " ".join(texts[:i]), " ".join(texts[i + 1:]))
            mark = "ok" if wrong == 0 else f"{wrong} WORDS DIFFER"
            print(f"{sid} seed {seed} {mark}: {said}")
            takes.append((s, audio, seed))
            k += len(s["say"])
        # the slowest tempo from voice.tempo up to voice.tempo_max that fits the scene
        tempo, top = v["tempo"], v.get("tempo_max", 1.0)
        while True:
            placed, spans, t_end = place(voice, v, takes, tempo)
            if t_end <= length[sid] - END_MARGIN:
                break
            if tempo >= top:
                raise SystemExit(f"{sid}: the narration ends at {t_end:.2f} s, in a scene of "
                                 f"{length[sid]} s")
            tempo = round(min(top, tempo + 0.01), 2)
        for t0, audio, *_ in placed:
            print(f"    {t0:5.2f}-{t0 + len(audio) / SR:5.2f} s")
        f0 = placed[0][0]
        buf = np.zeros(int(round((t_end - f0) * SR)) + 1, dtype=np.float32)
        for t0, audio, *_ in placed:
            off = int(round((t0 - f0) * SR))
            buf[off:off + len(audio)] += audio[:len(buf) - off]
        sf.write(out_dir / f"{sid}.wav", buf, SR, subtype="PCM_16")
        said = voice.heard(buf)  # the whole scene, heard once more as it will play
        wrong = edit_distance(voice.words(" ".join(refs) if refs else scene["text"]),
                              voice.words(said))
        if wrong:
            print(f"{sid}: in the whole scene Whisper hears {wrong} words differ: {said}")
        entry = {
            "file": f"assets/voice/{sid}.wav", "start": round(f0, 3),
            "length": round(len(buf) / SR, 3), "lufs": round(loudness(buf), 2),
            "tp": round(true_peak(buf), 2), "tempo": tempo,
            "sentences": [[round(t0, 3), round(t0 + len(a) / SR, 3), seed, tp]
                          for t0, a, seed, tp in placed],
            "words": [[round(a, 3), round(b, 3)] for a, b, _ in spans],
        }
        data["scenes"][sid] = entry
        print(f"{sid}: {f0:.2f}-{t_end:.2f} s of {length[sid]} s, tempo {tempo}, "
              f"{entry['lufs']} LUFS, {entry['tp']} dBTP")
        if refs:
            shown = [len(g[2].split()) for g in groups[sid]]
            times = caption_times([(a, b, n) for (a, b, _), n in zip(spans, shown, strict=True)],
                                  length[sid])
            for g, (a, b) in zip(groups[sid], times, strict=True):
                g[0], g[1] = a, b
    data["note"] = ("Written by tools/make_voice.py from src/voice.json: where each scene's "
                    "narration file starts (scene seconds), its loudness (LUFS) and true peak "
                    "(dBTP), each sentence's start, end, seed and tempo, and each caption group's "
                    "first and last word.")
    data["voice"] = v
    data["scenes"] = dict(sorted(data["scenes"].items()))
    data_path.write_text(json.dumps(data, indent=1) + "\n", encoding="utf-8", newline="\n")
    write_captions(cap_path, caps)
    return 0


def write_captions(path: Path, caps: dict) -> None:
    """captions.json in its own layout: one line per group."""
    caps["note"] = ("The narration of docs/video/script.md, word for word, in groups; times in "
                    "seconds from the start of each scene, from the words of the voice "
                    "(tools/make_voice.py). Scene 0 has no narration; scene 13's line is on its "
                    "end card.")
    lines = ["{", f'  "note": {json.dumps(caps["note"])},', '  "scenes": [']
    for n, s in enumerate(caps["scenes"]):
        lines.append(f'    {{"scene": "{s["scene"]}", "groups": [')
        rows = [f'      [{a:g}, {b:g}, {json.dumps(t, ensure_ascii=False)}]'
                for a, b, t in s["groups"]]
        end = "]}" + ("," if n + 1 < len(caps["scenes"]) else "")
        lines.append(",\n".join(rows) + end)
    lines += ["  ]", "}"]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
