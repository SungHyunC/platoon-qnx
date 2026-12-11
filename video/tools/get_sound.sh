#!/usr/bin/env bash
# Copy the film's sound effects (the names src/sound.json uses) from HyperFrames' bundled
# library to assets/sfx/<name>.mp3. They are Pixabay-licensed: free to use in the film,
# but not to pass on as files, so assets/sfx/ is not in the repository. Needs Node (npx)
# and Python. Run from anywhere; it works in video/.
set -euo pipefail
cd "$(dirname "$0")/.."
export HYPERFRAMES_NO_TELEMETRY=1 DO_NOT_TRACK=1 HYPERFRAMES_NO_UPDATE_CHECK=1
mkdir -p assets/sfx
names=$(python -c "import json; print(' '.join(sorted({c['sfx'] for c in json.load(open('src/sound.json', encoding='utf-8'))['cues']})))")
for name in $names; do
  # --local-only: the bundled library, no search on the network
  path=$(npx --yes hyperframes@0.10.25 media-use resolve --type sfx --intent "$name" \
           --local-only --project . --json | tail -n 1 |
         python -c "import json, sys; d = json.load(sys.stdin); print(d['path'] if d.get('ok') else '')")
  if [ -z "$path" ]; then
    echo "$name: not in the bundled library" >&2
    exit 1
  fi
  cp "$path" "assets/sfx/$name.mp3"
  echo "assets/sfx/$name.mp3 <- $path"
done
