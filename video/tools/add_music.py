"""Add the music bed to a rendered film without rendering the picture again.

    python tools/add_music.py <film.mp4> <bed audio> <out.mp4> [LUFS]

The bed is looped to the film's length, normalised to the given loudness (default
-18 LUFS, EBU R128, one pass), faded in over 1.5 s and out over the last 4 s. The
picture is copied as it is. Needs ffmpeg and ffprobe on the PATH.

(A later `hyperframes render` gives the same film with the bed in it: tools/build.py
adds the <audio> element when assets/bgm/bed.* exists.)
"""

from __future__ import annotations

import subprocess
import sys


def duration(path: str) -> float:
    out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration",
                          "-of", "default=nw=1:nk=1", path],
                         capture_output=True, text=True, check=True).stdout
    return float(out.strip())


def main(argv: list[str]) -> int:
    if len(argv) not in (4, 5):
        print(__doc__)
        return 2
    film, bed, out = argv[1:4]
    lufs = float(argv[4]) if len(argv) == 5 else -18.0
    d = duration(film)
    chain = (f"[1:a]atrim=0:{d:.3f},asetpts=N/SR/TB,"
             f"loudnorm=I={lufs}:TP=-2:LRA=11,aresample=48000,"
             f"afade=t=in:st=0:d=1.5,afade=t=out:st={d - 4:.3f}:d=4[a]")
    subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", film, "-stream_loop", "-1", "-i", bed,
                    "-filter_complex", chain, "-map", "0:v", "-map", "[a]",
                    "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-t", f"{d:.3f}",
                    "-movflags", "+faststart", out], check=True)
    print(f"{out}: {duration(out):.3f} s, bed at {lufs} LUFS")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
