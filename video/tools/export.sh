#!/usr/bin/env bash
# export.sh: run tools/export_data.py on the recorded runs, writing video/data/*.json.
#
# The raw run logs are not in the repository (.gitignore keeps experiments/runs*/ out), so
# this needs your own copies, laid out as platoon.experiments and platoon.report use them:
#
#   PLQ_RUNS_DIR        DIR with DIR/qnx/<run> (the result runs) and DIR/qnx_set1/<run>
#                       (the first set, for the timeout scene); default experiments/runs
#   PLQ_VIDEO_RUNS_DIR  DIR with DIR/qnx/video_kill_truck2 (the run made for the video);
#                       default experiments/runs_video
#   PY                  a Python with numpy; default python3
#
# On Windows run it inside WSL:
#   MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash /mnt/c/.../video/tools/export.sh
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
repo=$(cd "$here/.." && pwd)
runs=${PLQ_RUNS_DIR:-$repo/experiments/runs}
vruns=${PLQ_VIDEO_RUNS_DIR:-$repo/experiments/runs_video}
py=${PY:-python3}
export PYTHONPATH=$repo/host
"$py" "$here/tools/export_data.py" "$repo" "$runs/qnx" "$vruns/qnx" "$runs/qnx_set1" \
      "$here/data"
